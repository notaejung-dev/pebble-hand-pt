// Hand PT — 손 제스처 프레젠터 (Pebble Time 2 / emery)
// 메뉴: LIVE(실시간 인식) / 에어 마우스 / 제스처 보정(내 기준 새로 등록)
//  - LIVE: 인식한 제스처와 버튼을 폰 도우미 앱으로 보냄 → 도우미가 PC에 방향키·Enter 를 보냄
//          위 버튼 = 선택(Enter), 아래 버튼 = 이전(←), 뒤로 = 메뉴
//  - 제스처 보정: 왼쪽 → 오른쪽 → 위 → 아래 → 평소 손짓 순서로 5번씩 해서 내 기준을 등록
//          등록한 기준은 폰 도우미에 저장되고, LIVE 를 켤 때 도우미가 시계로 보내 줌
//  - 에어 마우스 (자이로 펌웨어 전용): 팔을 돌리는 만큼 PC 커서가 움직임, 손목을 탁 굽히면 왼쪽 클릭
//          가운데 = 멈춤/다시 시작, 가운데 두 번 = 가속 켬/끔, 가운데 길게 = 영점 다시 잡기, 아래 = 오른쪽 클릭, 위 = 속도, 위 길게 = 클릭 감도, 아래 길게 = 축 바꾸기
//          자이로 SDK로 빌드할 때만(HANDPT_GYRO) 메뉴에 나옴 → 보통 SDK로는 예전처럼 LIVE·보정만
#include <pebble.h>
#include "gesture.h"
#include "airmouse.h"

// ── 설정값 ─────────────────────────────────────────────
#define BATCH_SIZE       10           // 센서가 한 번에 넘겨주는 묶음 크기 (100Hz 에서 0.1초)
#define CAL_REPEAT       5            // 제스처 보정: 동작마다 등록 횟수
#define CAL_TIMEOUT_MS   2500         // 제스처 보정: "지금!" 뒤 동작을 기다리는 시간
#define MAX_EXTRA        80           // 시계에 둘 수 있는 내 기준 개수 (도우미가 동작마다 15개씩 보관)

// 메뉴
#ifdef HANDPT_GYRO
#define MENU_LIVE  0
#define MENU_MOUSE 1
#define MENU_CAL   2
#define MENU_COUNT 3
static const char *MENU_NAMES[MENU_COUNT] = { "LIVE", "에어 마우스", "제스처 보정" };
#else
// 자이로가 없는 보통 SDK: 에어 마우스 메뉴를 숨김
#define MENU_LIVE  0
#define MENU_MOUSE (-1)
#define MENU_CAL   1
#define MENU_COUNT 2
static const char *MENU_NAMES[MENU_COUNT] = { "LIVE", "제스처 보정" };
#endif

// 시계에 저장하는 설정 번호
#define PK_MOUSE_SPEED 1
#define PK_MOUSE_CLICK 2
#define PK_MOUSE_AXIS  4            // 축 설정 (3번은 자동 축 이전 값이라 안 씀: 새 기본값 자동으로 시작)
#define PK_MOUSE_ACCEL 5            // 가속 켬/끔 (가운데 두 번)

// 화면 상태
typedef enum {
  ST_MENU,        // 메뉴
  ST_LIVE,        // 실시간 인식
  ST_MOUSE,       // 에어 마우스
  ST_CAL_READY,   // 보정: 가운데 버튼 누르기를 기다림
  ST_CAL_GO,      // 보정: 동작을 기다리는 중
  ST_CAL_DONE     // 보정: 25번 모두 끝
} AppState;

// 제스처 보정 순서와 이름
#define CAL_STEPS 5
static const int CAL_ORDER[CAL_STEPS] = { G_LEFT, G_RIGHT, G_UP, G_DOWN, G_NONE };
static const char *CAL_NAMES[CAL_STEPS] = { "왼쪽", "오른쪽", "위", "아래", "평소 손짓" };
static const char *CAL_HINTS[CAL_STEPS] = {
  "손을 왼쪽으로 휘젓기", "손을 오른쪽으로 휘젓기", "손을 위로 빠르게",
  "손을 아래로 빠르게", "말하며 손짓하기·가리키기"
};

// LIVE 화면 표시용 번호 (제스처 번호와 겹치지 않게)
#define LIVE_SELECT 10
#define LIVE_PREV   11

// ── 전역 변수 ──────────────────────────────────────────
static Window *s_window;
static Layer *s_canvas;
static AppState s_state = ST_MENU;
static int s_menu = MENU_LIVE;

// 인식기
static GestureState s_gesture;

// 내 기준 (폰 도우미가 보내 준 것 + 이번에 보정한 것)
static int16_t s_extra[MAX_EXTRA][G_WIN][3];
static uint8_t s_extra_label[MAX_EXTRA];
static int s_extra_count = 0;
static int s_extra_expected = 0;              // 도우미가 보낸다고 한 개수

// LIVE 상태
static int s_live_last = -1;                  // 마지막 결과 (-1 = 아직 없음)
static int s_live_dist = 0;                   // 그때 기준과의 차이
static int s_live_count = 0;                  // 횟수

// 에어 마우스 상태
static AirMouse s_am;
static char s_mouse_msg[48] = "";             // 마지막 클릭 안내
static int s_gyro_hz = -1;                     // 지난 1초 동안 받은 자이로 샘플 수 (-1 = 아직 모름, 공식 SDK 빌드에서는 늘 -1)

// 제스처 보정 상태
static int s_cal_step = 0;                    // 지금 동작 (CAL_ORDER 번호)
static int s_cal_rep = 0;                     // 그 동작에서 등록한 횟수
static char s_cal_msg[96] = "";               // 직전 결과 안내 (한글 30자까지)
static AppTimer *s_cal_timer = NULL;

// 폰 도우미 상태 (도우미가 STATUS/NAME 으로 알려 줌)
static int s_phone_status = -1;               // -1 모름, 0 도우미 꺼짐, 1 PC 연결됨, 2 PC 연결 안 됨, 3 블루투스 문제
static char s_phone_name[72] = "";            // PC 이름 또는 짧은 안내 (한글 20자까지)

// ── 폰으로 보내기 (대기열) ─────────────────────────────
// 짧은 메시지: 제스처 0~3, 선택 4, 인사 MSG_HELLO / 내 기준 등록: MSG_CAL (내용은 s_q_cal 에)
#define MSG_SELECT 4
#define MSG_HELLO  100
#define MSG_CAL    101
#define MSG_MOUSE  102
#define Q_MAX      8
typedef struct {
  uint8_t type; uint8_t label; int16_t win[G_WIN][3];   // 보정 결과
  int16_t dx, dy; uint8_t btn;                          // 에어 마우스
} QItem;
static QItem s_q[Q_MAX];
static int s_q_len = 0;
static bool s_q_busy = false;                 // 대기열 맨 앞을 보내는 중

// 대기열 맨 앞을 보냄 (이미 보내는 중이면 기다림)
static void pump_queue(void) {
  if (s_q_busy || s_q_len == 0) return;
  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;
  QItem *q = &s_q[0];
  if (q->type == MSG_HELLO) {
    dict_write_uint8(it, MESSAGE_KEY_CMD, 1);
  } else if (q->type == MSG_MOUSE) {
    dict_write_int16(it, MESSAGE_KEY_MOUSE_DX, q->dx);
    dict_write_int16(it, MESSAGE_KEY_MOUSE_DY, q->dy);
    if (q->btn) dict_write_uint8(it, MESSAGE_KEY_MOUSE_BTN, q->btn);
  } else if (q->type == MSG_CAL) {
    dict_write_uint8(it, MESSAGE_KEY_CAL_LABEL, q->label);
    dict_write_data(it, MESSAGE_KEY_CAL_DATA, (const uint8_t *)q->win, sizeof(q->win));
  } else {
    dict_write_uint8(it, MESSAGE_KEY_GESTURE, q->type);
  }
  if (app_message_outbox_send() == APP_MSG_OK) s_q_busy = true;
}

// 대기열 맨 앞 지우기
static void queue_pop(void) {
  if (s_q_len == 0) return;
  for (int i = 1; i < s_q_len; i++) s_q[i - 1] = s_q[i];
  s_q_len--;
}

// 대기열에 넣고 보내기 (가득 차면 보내는 중이 아닌 가장 오래된 것을 버림)
static QItem *queue_push(uint8_t type) {
  if (s_q_len == Q_MAX) {
    if (s_q_busy) {
      for (int i = 2; i < s_q_len; i++) s_q[i - 1] = s_q[i];   // 맨 앞(보내는 중)은 두고 두 번째를 버림
      s_q_len--;
    } else {
      queue_pop();
    }
  }
  QItem *q = &s_q[s_q_len++];
  q->type = type;
  return q;
}

// 마우스 이동·클릭을 대기열에 넣기: 아직 안 보낸 마우스 메시지가 끝에 있으면 합쳐서 밀리지 않게
static void queue_mouse(int16_t dx, int16_t dy, uint8_t btn) {
  if (s_q_len > 0) {
    QItem *last = &s_q[s_q_len - 1];
    bool sending = s_q_busy && s_q_len == 1;  // 맨 앞(보내는 중)은 건드리지 않음
    if (!sending && last->type == MSG_MOUSE && !(last->btn && btn)) {
      int32_t nx = last->dx + dx, ny = last->dy + dy;
      last->dx = (int16_t)(nx > 2000 ? 2000 : nx < -2000 ? -2000 : nx);
      last->dy = (int16_t)(ny > 2000 ? 2000 : ny < -2000 ? -2000 : ny);
      if (btn) last->btn = btn;
      pump_queue();
      return;
    }
  }
  QItem *q = queue_push(MSG_MOUSE);
  q->dx = dx; q->dy = dy; q->btn = btn;
  pump_queue();
}

// 보낸 것이 도착함 → 다음 것
static void outbox_sent(DictionaryIterator *it, void *ctx) {
  if (s_q_busy) { s_q_busy = false; queue_pop(); }
  pump_queue();
}

// 못 보냄 → 버리고 '폰 응답 없음' 표시
static void outbox_failed(DictionaryIterator *it, AppMessageResult reason, void *ctx) {
  if (s_q_busy) { s_q_busy = false; queue_pop(); }
  s_phone_status = 0;
  snprintf(s_phone_name, sizeof(s_phone_name), "폰 도우미 응답 없음");
  layer_mark_dirty(s_canvas);
  pump_queue();
}

// 도우미가 보낸 것 받기: PC 상태, 내 기준
static void inbox_received(DictionaryIterator *it, void *ctx) {
  Tuple *st = dict_find(it, MESSAGE_KEY_STATUS);
  if (st) s_phone_status = st->value->uint8;
  Tuple *nm = dict_find(it, MESSAGE_KEY_NAME);
  if (nm) snprintf(s_phone_name, sizeof(s_phone_name), "%s", nm->value->cstring);

  // 내 기준 받기 시작: 개수를 알려 주면 비우고 새로 받음
  Tuple *tc = dict_find(it, MESSAGE_KEY_TPL_COUNT);
  if (tc) {
    s_extra_count = 0;
    s_extra_expected = tc->value->int32;
    gesture_set_extra((const int16_t (*)[G_WIN][3])s_extra, s_extra_label, 0);
  }
  // 내 기준 하나
  Tuple *tl = dict_find(it, MESSAGE_KEY_TPL_LABEL);
  Tuple *td = dict_find(it, MESSAGE_KEY_TPL_DATA);
  if (tl && td && td->length == sizeof(s_extra[0]) && s_extra_count < MAX_EXTRA) {
    memcpy(s_extra[s_extra_count], td->value->data, sizeof(s_extra[0]));
    s_extra_label[s_extra_count] = tl->value->uint8;
    s_extra_count++;
    gesture_set_extra((const int16_t (*)[G_WIN][3])s_extra, s_extra_label, s_extra_count);
  }
  layer_mark_dirty(s_canvas);
}

// 방금 보정한 움직임을 시계의 내 기준에도 바로 넣기 (다음 LIVE 때 도우미가 다시 보내 줌)
static void add_extra_now(uint8_t label, const int16_t (*win)[3]) {
  if (s_extra_count >= MAX_EXTRA) return;
  memcpy(s_extra[s_extra_count], win, sizeof(s_extra[0]));
  s_extra_label[s_extra_count] = label;
  s_extra_count++;
  gesture_set_extra((const int16_t (*)[G_WIN][3])s_extra, s_extra_label, s_extra_count);
}

// ── 가속도 → 인식기 ────────────────────────────────────
static void cal_captured(const int16_t (*win)[3]);

static void accel_handler(AccelData *data, uint32_t num) {
  if (s_state == ST_MOUSE) {
    // 에어 마우스: 가속도는 손목 굽히기 클릭만 봄 (이동은 자이로)
    for (uint32_t i = 0; i < num; i++) airmouse_accel(&s_am, data[i].x, data[i].y, data[i].z);
    return;
  }
  for (uint32_t i = 0; i < num; i++) {
    GestureResult r;
    if (!gesture_push(&s_gesture, data[i].x, data[i].y, data[i].z, &r, -1)) continue;

    if (s_state == ST_LIVE) {
      if (r.gesture < 0 || r.gesture == G_NONE) continue;   // 평소 손짓으로 판단 → 무시
      s_live_last = r.gesture;
      s_live_dist = r.distance;
      s_live_count++;
      vibes_short_pulse();
      queue_push((uint8_t)r.gesture);         // 도우미 → PC 방향키
      pump_queue();
      layer_mark_dirty(s_canvas);
    } else if (s_state == ST_CAL_GO) {
      cal_captured((const int16_t (*)[3])s_gesture.last_win);
    }
    // 메뉴·보정 대기 중의 움직임은 무시 (기준 자세만 계속 따라감)
  }
}

// 센서 켜기/끄기 (LIVE·보정 화면에서만 켬)
static void sensor_on(void) {
  gesture_reset(&s_gesture);
  accel_data_service_subscribe(BATCH_SIZE, accel_handler);
  accel_service_set_sampling_rate(ACCEL_SAMPLING_100HZ);
}
#ifdef HANDPT_GYRO
// ── 자이로 → 에어 마우스 ───────────────────────────────
static bool s_gyro_on = false;
static uint32_t s_gyro_cnt = 0;                // 이번 1초 동안 받은 샘플 수
static uint64_t s_gyro_t0 = 0;                 // 이번 1초를 센 시작 시각(ms)

// 자이로 묶음(100Hz 10샘플 = 0.1초)마다: 이동량·클릭을 폰으로
static void gyro_handler(GyroData *data, uint32_t num, uint64_t timestamp) {
  if (s_state != ST_MOUSE) return;
  // 자이로가 실제로 들어오는지 화면에 보이려고 초당 샘플 수를 셈
  s_gyro_cnt += num;
  if (s_gyro_t0 == 0) s_gyro_t0 = timestamp;
  if (timestamp - s_gyro_t0 >= 1000) {
    s_gyro_hz = (int)(s_gyro_cnt * 1000 / (uint32_t)(timestamp - s_gyro_t0));
    s_gyro_cnt = 0;
    s_gyro_t0 = timestamp;
  }
  for (uint32_t i = 0; i < num; i++) {
    AirMouseOut o;
    if (!airmouse_gyro(&s_am, data[i].x, data[i].y, data[i].z, &o)) continue;
    if (o.dx || o.dy || o.click) queue_mouse(o.dx, o.dy, o.click);
    if (o.click == 1) {
      vibes_short_pulse();
      snprintf(s_mouse_msg, sizeof(s_mouse_msg), "왼쪽 클릭! (흔들림 %d)", s_am.last_peak);
    }
    layer_mark_dirty(s_canvas);               // 각속도·흔들림 표시를 0.1초마다 새로
  }
}

// 자이로 켜기/끄기: 구독한 동안만 센서가 켜짐 (에어 마우스 화면에서만)
static void gyro_on(void) {
  gyro_service_set_sampling_rate(GYRO_SAMPLING_100HZ);
  s_gyro_hz = -1; s_gyro_cnt = 0; s_gyro_t0 = 0;
  gyro_data_service_subscribe(BATCH_SIZE, gyro_handler);
  s_gyro_on = true;
}
static void gyro_off(void) {
  if (!s_gyro_on) return;
  gyro_data_service_unsubscribe();
  s_gyro_on = false;
}
#endif

static void sensor_off(void) {
  accel_data_service_unsubscribe();
#ifdef HANDPT_GYRO
  gyro_off();
#endif
}

// ── LIVE ───────────────────────────────────────────────
static void start_live(void) {
  s_live_last = -1;
  s_live_count = 0;
  s_state = ST_LIVE;
  queue_push(MSG_HELLO);                      // 도우미에게 인사 → PC 상태와 내 기준을 보내 줌
  pump_queue();
  sensor_on();
  layer_mark_dirty(s_canvas);
}

// ── 에어 마우스 ────────────────────────────────────────
static void click_config(void *ctx);

// 버튼 설정을 지금 화면에 맞게 다시 함 (가운데 두 번 누르기는 에어 마우스 화면에서만 받음)
//   버튼 처리 도중에 바꾸지 않도록 잠깐 뒤에 바꿈
static void reconfig_cb(void *ctx) {
  window_set_click_config_provider(s_window, click_config);
}
static void reconfig_clicks(void) {
  app_timer_register(20, reconfig_cb, NULL);
}

static void start_mouse(void) {
  airmouse_reset(&s_am);
  snprintf(s_mouse_msg, sizeof(s_mouse_msg), "앞을 가리키고 0.5초 가만히");
  s_state = ST_MOUSE;
  reconfig_clicks();
  queue_push(MSG_HELLO);                      // 도우미에게 인사 → PC 상태를 알려 줌
  pump_queue();
  sensor_on();                                // 가속도: 손목 굽히기 클릭
#ifdef HANDPT_GYRO
  gyro_on();                                  // 자이로: 커서 이동
#endif
  layer_mark_dirty(s_canvas);
}

// ── 제스처 보정 ────────────────────────────────────────
static void cal_timeout(void *ctx);

// 보정 시작: 첫 동작부터
static void start_cal(void) {
  s_cal_step = 0;
  s_cal_rep = 0;
  snprintf(s_cal_msg, sizeof(s_cal_msg), "가운데 버튼을 누르고 동작하세요");
  s_state = ST_CAL_READY;
  sensor_on();
  layer_mark_dirty(s_canvas);
}

// 한 번 등록이 끝나면 다음 차례로
static void cal_advance(void) {
  s_cal_rep++;
  if (s_cal_rep >= CAL_REPEAT) {
    s_cal_rep = 0;
    s_cal_step++;
  }
  if (s_cal_step >= CAL_STEPS) {
    s_state = ST_CAL_DONE;
    sensor_off();
    vibes_long_pulse();
  } else {
    s_state = ST_CAL_READY;
  }
}

// "지금!" 뒤 움직임을 잡음 → 내 기준으로 저장
static void cal_captured(const int16_t (*win)[3]) {
  if (s_cal_timer) { app_timer_cancel(s_cal_timer); s_cal_timer = NULL; }
  uint8_t label = (uint8_t)CAL_ORDER[s_cal_step];
  QItem *q = queue_push(MSG_CAL);             // 도우미에 저장
  q->label = label;
  memcpy(q->win, win, sizeof(q->win));
  pump_queue();
  add_extra_now(label, win);                  // 시계에서도 바로 사용
  vibes_double_pulse();
  snprintf(s_cal_msg, sizeof(s_cal_msg), "%s %d번째 저장됨", CAL_NAMES[s_cal_step], s_cal_rep + 1);
  cal_advance();
  layer_mark_dirty(s_canvas);
}

// 기다리는 시간 안에 움직임이 없었음
static void cal_timeout(void *ctx) {
  s_cal_timer = NULL;
  if (s_state != ST_CAL_GO) return;
  if (CAL_ORDER[s_cal_step] == G_NONE) {
    // 평소 손짓이 제스처로 안 잡힘 = 좋은 결과. 저장할 것은 없고 다음으로
    snprintf(s_cal_msg, sizeof(s_cal_msg), "평소 손짓 %d번째: 잡히지 않음 (좋아요)", s_cal_rep + 1);
    vibes_double_pulse();
    cal_advance();
  } else {
    // 제스처가 안 잡힘: 횟수는 그대로, 다시
    snprintf(s_cal_msg, sizeof(s_cal_msg), "움직임이 작아요. 조금 더 크게 다시!");
    vibes_long_pulse();
    s_state = ST_CAL_READY;
  }
  layer_mark_dirty(s_canvas);
}

// 가운데 버튼: 이번 동작 시작
static void cal_go(void) {
  s_state = ST_CAL_GO;
  vibes_short_pulse();
  s_cal_timer = app_timer_register(CAL_TIMEOUT_MS, cal_timeout, NULL);
  layer_mark_dirty(s_canvas);
}

// ── 화면 그리기 ────────────────────────────────────────
// 제스처별 글자 색
static GColor gesture_color(int g) {
  switch (g) {
    case G_LEFT:  return GColorBlue;
    case G_RIGHT: return GColorRed;
    case G_UP:    return GColorIslamicGreen;
    case G_DOWN:  return GColorOrange;
    default:      return GColorBlack;
  }
}

// 글 한 줄 그리기 (가운데 정렬)
static void text_c(GContext *ctx, const char *t, const char *font, GRect r, GColor c) {
  graphics_context_set_text_color(ctx, c);
  graphics_draw_text(ctx, t, fonts_get_system_font(font), r, GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
}

// 메뉴 화면: 고른 항목을 크게
static void draw_menu(GContext *ctx, GRect b) {
  text_c(ctx, "Hand PT", FONT_KEY_GOTHIC_24_BOLD, GRect(0, 6, b.size.w, 30), GColorBlack);
  text_c(ctx, MENU_NAMES[s_menu], FONT_KEY_GOTHIC_28_BOLD, GRect(0, 70, b.size.w, 40), GColorBlue);
  char line[64];
  snprintf(line, sizeof(line), "내 기준 %d개", s_extra_count);
  text_c(ctx, s_menu == MENU_LIVE ? "PC로 슬라이드 넘기기"
             : s_menu == MENU_MOUSE ? "팔 기울기로 PC 커서 움직이기" : "내 동작으로 기준 새로 등록",
         FONT_KEY_GOTHIC_18, GRect(0, 116, b.size.w, 24), GColorDarkGray);
  text_c(ctx, line, FONT_KEY_GOTHIC_18, GRect(0, 140, b.size.w, 24), GColorDarkGray);
  text_c(ctx, "위·아래: 고르기\n가운데: 시작", FONT_KEY_GOTHIC_18, GRect(0, 172, b.size.w, 44), GColorBlack);
}

// LIVE 화면: PC 상태, 마지막 결과를 크게
static void draw_live(GContext *ctx, GRect b) {
  char line[64];
  text_c(ctx, "LIVE", FONT_KEY_GOTHIC_24_BOLD, GRect(0, 2, b.size.w, 30), GColorDarkGray);

  // PC 연결 상태 (초록 = 연결됨, 빨강 = 문제)
  const char *pc = s_phone_name[0] ? s_phone_name : "폰 도우미 연결 중...";
  graphics_context_set_text_color(ctx, s_phone_status == 1 ? GColorIslamicGreen
                                       : (s_phone_status < 0 ? GColorDarkGray : GColorRed));
  graphics_draw_text(ctx, pc, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(4, 32, b.size.w - 8, 24), GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

  const char *big = (s_live_last < 0) ? "..." : (s_live_last == LIVE_SELECT) ? "SELECT"
                  : (s_live_last == LIVE_PREV) ? "PREV" : gesture_name(s_live_last);
  text_c(ctx, big, FONT_KEY_BITHAM_42_BOLD, GRect(0, 74, b.size.w, 50), gesture_color(s_live_last));

  if (s_live_last == LIVE_SELECT || s_live_last == LIVE_PREV) {
    snprintf(line, sizeof(line), "#%d  button", s_live_count);
  } else if (s_live_last >= 0) {
    snprintf(line, sizeof(line), "#%d  dist %d", s_live_count, s_live_dist);
  } else {
    snprintf(line, sizeof(line), "waiting for gesture");
  }
  text_c(ctx, line, FONT_KEY_GOTHIC_18, GRect(0, 136, b.size.w, 22), GColorDarkGray);

  // 내 기준 받는 중이면 표시
  if (s_extra_expected > 0 && s_extra_count < s_extra_expected) {
    snprintf(line, sizeof(line), "내 기준 받는 중 %d/%d", s_extra_count, s_extra_expected);
  } else {
    snprintf(line, sizeof(line), "내 기준 %d개", s_extra_count);
  }
  text_c(ctx, line, FONT_KEY_GOTHIC_14, GRect(0, 160, b.size.w, 18), GColorDarkGray);

  text_c(ctx, "UP:select  DOWN:prev  BACK:menu", FONT_KEY_GOTHIC_14, GRect(0, 206, b.size.w, 20), GColorDarkGray);
}

// 에어 마우스 화면: PC 상태, 움직임/멈춤, 속도·감도, 흔들림 세기
static void draw_mouse(GContext *ctx, GRect b) {
  char line[64];
  // 제목 옆에 자이로 상태: 초당 샘플 수가 보이면 자이로가 들어오는 중 (100Hz 설정이면 약 100)
  if (s_gyro_hz < 0) snprintf(line, sizeof(line), "에어 마우스 · 자이로 기다림");
  else snprintf(line, sizeof(line), "에어 마우스 · 자이로 %d/초", s_gyro_hz);
  text_c(ctx, line, FONT_KEY_GOTHIC_18_BOLD, GRect(0, 2, b.size.w, 24),
         s_gyro_hz == 0 ? GColorRed : GColorDarkGray);

  const char *pc = s_phone_name[0] ? s_phone_name : "폰 도우미 연결 중...";
  graphics_context_set_text_color(ctx, s_phone_status == 1 ? GColorIslamicGreen
                                       : (s_phone_status < 0 ? GColorDarkGray : GColorRed));
  graphics_draw_text(ctx, pc, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(4, 26, b.size.w - 8, 22), GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

  const char *st = !s_am.has_neutral ? "영점 잡는 중 (가만히)" : s_am.paused ? "멈춤" : "움직이는 중";
  text_c(ctx, st, FONT_KEY_GOTHIC_24_BOLD, GRect(0, 48, b.size.w, 30),
         s_am.paused ? GColorRed : GColorBlue);

  snprintf(line, sizeof(line), "속도 %d/%d %s · 클릭 %d/%d", s_am.speed + 1, AM_SPEED_LEVELS,
           s_am.accel ? "가속" : "가속없음", s_am.click_level + 1, AM_CLICK_LEVELS);
  text_c(ctx, line, FONT_KEY_GOTHIC_18, GRect(0, 78, b.size.w, 22), GColorBlack);

  // 축 잇기 방법과 세 축 각속도: 팔을 좌우·위아래로 돌려 보며 어느 축이 크게 변하는지 보고 축을 고름
  snprintf(line, sizeof(line), "축: %s", airmouse_axis_name(s_am.axis));
  text_c(ctx, line, FONT_KEY_GOTHIC_18, GRect(0, 98, b.size.w, 22), GColorBlack);
  snprintf(line, sizeof(line), "X %d  Y %d  Z %d 도/초", (int)(s_am.last_rate[0] / 1000),
           (int)(s_am.last_rate[1] / 1000), (int)(s_am.last_rate[2] / 1000));
  text_c(ctx, line, FONT_KEY_GOTHIC_18, GRect(0, 118, b.size.w, 22), GColorDarkGray);

  // 흔들림 세기: 클릭 동작이 기준을 넘는지, 조종할 때는 안 넘는지 보면서 감도를 맞춤
  snprintf(line, sizeof(line), "흔들림 %d / 클릭 기준 %d", s_am.last_peak,
           airmouse_click_threshold(s_am.click_level));
  text_c(ctx, line, FONT_KEY_GOTHIC_18, GRect(0, 138, b.size.w, 22),
         s_am.last_peak > airmouse_click_threshold(s_am.click_level) ? GColorRed : GColorDarkGray);

  text_c(ctx, s_mouse_msg, FONT_KEY_GOTHIC_18_BOLD, GRect(4, 158, b.size.w - 8, 22), GColorIslamicGreen);

  text_c(ctx, "가운데 멈춤  두 번 가속  길게 영점\n위 속도  위 길게 클릭감도\n아래 오른쪽클릭  아래 길게 축", FONT_KEY_GOTHIC_14,
         GRect(0, 180, b.size.w, 48), GColorDarkGray);
}

// 제스처 보정 화면: 지금 동작, 몇 번째, 안내
static void draw_cal(GContext *ctx, GRect b) {
  char line[64];
  if (s_state == ST_CAL_DONE) {
    text_c(ctx, "보정 완료!", FONT_KEY_GOTHIC_28_BOLD, GRect(0, 60, b.size.w, 40), GColorIslamicGreen);
    snprintf(line, sizeof(line), "내 기준 %d개", s_extra_count);
    text_c(ctx, line, FONT_KEY_GOTHIC_18, GRect(0, 106, b.size.w, 24), GColorDarkGray);
    text_c(ctx, "폰 도우미에 저장했어요\n뒤로: 메뉴", FONT_KEY_GOTHIC_18, GRect(0, 150, b.size.w, 44), GColorBlack);
    return;
  }
  snprintf(line, sizeof(line), "제스처 보정 %d/%d", s_cal_step + 1, CAL_STEPS);
  text_c(ctx, line, FONT_KEY_GOTHIC_18_BOLD, GRect(0, 2, b.size.w, 24), GColorDarkGray);

  text_c(ctx, CAL_NAMES[s_cal_step], FONT_KEY_GOTHIC_28_BOLD, GRect(0, 26, b.size.w, 36),
         gesture_color(CAL_ORDER[s_cal_step]));
  snprintf(line, sizeof(line), "%d / %d", s_cal_rep + 1, CAL_REPEAT);
  text_c(ctx, line, FONT_KEY_GOTHIC_24_BOLD, GRect(0, 62, b.size.w, 30), GColorBlack);
  text_c(ctx, CAL_HINTS[s_cal_step], FONT_KEY_GOTHIC_18, GRect(4, 92, b.size.w - 8, 24), GColorDarkGray);

  if (s_state == ST_CAL_GO) {
    text_c(ctx, "지금!", FONT_KEY_GOTHIC_28_BOLD, GRect(0, 128, b.size.w, 40), GColorRed);   // 한글은 GOTHIC 글꼴만 (언어팩)
  } else {
    text_c(ctx, s_cal_msg, FONT_KEY_GOTHIC_18, GRect(4, 122, b.size.w - 8, 44), GColorBlack);
    text_c(ctx, "가운데: 시작", FONT_KEY_GOTHIC_18_BOLD, GRect(0, 172, b.size.w, 24), GColorBlue);
  }
  text_c(ctx, "BACK: 그만하기", FONT_KEY_GOTHIC_14, GRect(0, 206, b.size.w, 20), GColorDarkGray);
}

// 상태에 맞는 화면 그리기
static void canvas_update(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  switch (s_state) {
    case ST_MENU: draw_menu(ctx, b); break;
    case ST_LIVE: draw_live(ctx, b); break;
    case ST_MOUSE: draw_mouse(ctx, b); break;
    default:      draw_cal(ctx, b); break;
  }
}

// ── 버튼 처리 ──────────────────────────────────────────
// 가운데: 메뉴에서는 시작, 보정에서는 이번 동작 시작
static void select_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == ST_MENU) {
    if (s_menu == MENU_LIVE) start_live();
    else if (s_menu == MENU_MOUSE) start_mouse();
    else start_cal();
  } else if (s_state == ST_MOUSE) {
    airmouse_toggle_pause(&s_am);             // 멈춤 / 다시 움직임 (멈춘 동안 커서는 안 움직임)
    vibes_short_pulse();
    snprintf(s_mouse_msg, sizeof(s_mouse_msg), "%s", s_am.paused ? "멈춤: 가운데로 다시 시작" : "다시 움직임");
    layer_mark_dirty(s_canvas);
  } else if (s_state == ST_CAL_READY) {
    cal_go();
  }
}

// 위: LIVE 에서는 선택(Enter), 에어 마우스에서는 속도, 메뉴에서는 이전 항목
static void up_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == ST_MOUSE) {
    s_am.speed = (s_am.speed + 1) % AM_SPEED_LEVELS;
    persist_write_int(PK_MOUSE_SPEED, s_am.speed);
    layer_mark_dirty(s_canvas);
    return;
  }
  if (s_state == ST_LIVE) {
    s_live_last = LIVE_SELECT;
    s_live_count++;
    vibes_short_pulse();
    queue_push(MSG_SELECT);                   // 도우미 → PC Enter
    pump_queue();
    layer_mark_dirty(s_canvas);
  } else if (s_state == ST_MENU) {
    s_menu = (s_menu + MENU_COUNT - 1) % MENU_COUNT;
    layer_mark_dirty(s_canvas);
  }
}

// 위 길게: 에어 마우스에서 클릭 감도
static void up_long(ClickRecognizerRef rec, void *ctx) {
  if (s_state != ST_MOUSE) return;
  s_am.click_level = (s_am.click_level + 1) % AM_CLICK_LEVELS;
  persist_write_int(PK_MOUSE_CLICK, s_am.click_level);
  vibes_short_pulse();
  layer_mark_dirty(s_canvas);
}

// 아래: LIVE 에서는 이전(←), 에어 마우스에서는 오른쪽 클릭, 메뉴에서는 다음 항목
static void down_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == ST_MOUSE) {
    airmouse_right_click(&s_am);              // 다음 0.1초 결과로 오른쪽 클릭이 나감
    vibes_short_pulse();
    snprintf(s_mouse_msg, sizeof(s_mouse_msg), "오른쪽 클릭!");
    layer_mark_dirty(s_canvas);
    return;
  }
  if (s_state == ST_LIVE) {
    s_live_last = LIVE_PREV;
    s_live_count++;
    vibes_short_pulse();
    queue_push(G_LEFT);                       // 도우미 → PC ← 키 (파워포인트 이전 슬라이드)
    pump_queue();
    layer_mark_dirty(s_canvas);
  } else if (s_state == ST_MENU) {
    s_menu = (s_menu + 1) % MENU_COUNT;
    layer_mark_dirty(s_canvas);
  }
}

// 가운데 두 번: 에어 마우스에서 가속 켜기/끄기
//   가속 없음 = 돌린 각도에 비례해서만 움직임 (빠르기와 상관없이 같은 손짓 = 같은 거리)
static void select_double(ClickRecognizerRef rec, void *ctx) {
  if (s_state != ST_MOUSE) return;
  s_am.accel = !s_am.accel;
  persist_write_int(PK_MOUSE_ACCEL, s_am.accel);
  vibes_short_pulse();
  snprintf(s_mouse_msg, sizeof(s_mouse_msg), "%s", s_am.accel ? "가속 켬: 빨리 돌리면 더 멀리" : "가속 끔: 각도만큼만");
  layer_mark_dirty(s_canvas);
}

// 가운데 길게: 에어 마우스에서 영점 다시 잡기 (가만히 있어도 커서가 흐를 때)
static void select_long(ClickRecognizerRef rec, void *ctx) {
  if (s_state != ST_MOUSE) return;
  airmouse_rezero(&s_am);
  vibes_short_pulse();
  snprintf(s_mouse_msg, sizeof(s_mouse_msg), "영점: 0.5초 가만히");
  layer_mark_dirty(s_canvas);
}

// 아래 길게: 에어 마우스에서 축 바꾸기 (손목의 어느 회전을 좌우·위아래로 쓸지 6가지 중 하나)
static void down_long(ClickRecognizerRef rec, void *ctx) {
  if (s_state != ST_MOUSE) return;
  s_am.axis = (s_am.axis + 1) % AM_AXIS_MODES;
  persist_write_int(PK_MOUSE_AXIS, s_am.axis);
  vibes_short_pulse();
  snprintf(s_mouse_msg, sizeof(s_mouse_msg), "축: %s", airmouse_axis_name(s_am.axis));
  layer_mark_dirty(s_canvas);
}

// 뒤로: 메뉴에서는 앱 종료, 다른 화면에서는 메뉴로
static void back_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == ST_MENU) {
    window_stack_pop_all(true);
    return;
  }
  if (s_cal_timer) { app_timer_cancel(s_cal_timer); s_cal_timer = NULL; }
  sensor_off();
  int was_mouse = s_state == ST_MOUSE;
  s_state = ST_MENU;
  if (was_mouse) reconfig_clicks();         // 가운데 두 번 받기를 끔 (메뉴·보정에서 가운데가 바로 반응하게)
  layer_mark_dirty(s_canvas);
}

static void click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_long_click_subscribe(BUTTON_ID_SELECT, 600, select_long, NULL);
  // 에어 마우스 화면에서만 가운데 두 번 누르기를 받음 (받으면 한 번 누르기가 0.25초 늦게 반응하므로)
  if (s_state == ST_MOUSE) window_multi_click_subscribe(BUTTON_ID_SELECT, 2, 2, 250, true, select_double);
  window_single_click_subscribe(BUTTON_ID_UP, up_click);
  window_long_click_subscribe(BUTTON_ID_UP, 600, up_long, NULL);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click);
  window_long_click_subscribe(BUTTON_ID_DOWN, 600, down_long, NULL);
  window_single_click_subscribe(BUTTON_ID_BACK, back_click);
}

// ── 앱 시작/종료 ───────────────────────────────────────
static void window_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  s_canvas = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_canvas, canvas_update);
  layer_add_child(root, s_canvas);
}

static void window_unload(Window *w) {
  layer_destroy(s_canvas);
}

// 알림 등으로 앱이 가려졌다 돌아오면 시스템이 백라이트 색을 되돌리므로 다시 검정으로
static void focus_handler(bool in_focus) {
  if (in_focus) light_set_color_rgb888(0x000000);
}

static void init(void) {
  // 에어 마우스 설정 불러오기 (속도·클릭 감도·축)
  s_am.speed = persist_exists(PK_MOUSE_SPEED) ? persist_read_int(PK_MOUSE_SPEED) : AM_SPEED_DEFAULT;
  s_am.click_level = persist_exists(PK_MOUSE_CLICK) ? persist_read_int(PK_MOUSE_CLICK) : AM_CLICK_DEFAULT;
  if (s_am.speed < 0 || s_am.speed >= AM_SPEED_LEVELS) s_am.speed = AM_SPEED_DEFAULT;
  if (s_am.click_level < 0 || s_am.click_level >= AM_CLICK_LEVELS) s_am.click_level = AM_CLICK_DEFAULT;
  // 축 설정 불러오기 (아래 길게로 바꾼 값)
  s_am.axis = persist_exists(PK_MOUSE_AXIS) ? persist_read_int(PK_MOUSE_AXIS) : AM_AXIS_DEFAULT;
  if (s_am.axis < 0 || s_am.axis >= AM_AXIS_MODES) s_am.axis = AM_AXIS_DEFAULT;
  // 가속 설정 불러오기 (가운데 두 번으로 바꾼 값, 처음엔 가속 없음)
  s_am.accel = persist_exists(PK_MOUSE_ACCEL) ? (persist_read_int(PK_MOUSE_ACCEL) ? 1 : 0) : AM_ACCEL_DEFAULT;
  s_am.straight = 0;                          // 가로·세로로만 움직이기는 끔 (태정님 요청으로 취소, 대각선 허용)

  // 앱이 켜져 있는 동안 백라이트 빛을 없앰: 손목을 흔들어 불이 켜져도 색을 검정으로 칠해 빛이 안 나게 함
  // (백라이트를 강제로 끄는 기능은 SDK에 없음. 컬러 백라이트 시계에서만 효과, 앱을 나가면 시스템이 원래 색으로 되돌림)
  light_set_color_rgb888(0x000000);
  app_focus_service_subscribe(focus_handler);

  // 폰과 메시지 주고받기 준비 (받는 쪽은 내 기준 하나가, 보내는 쪽은 보정 결과 하나가 들어갈 만큼)
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_register_inbox_received(inbox_received);
  app_message_open(512, 512);

  s_window = window_create();
  window_set_click_config_provider(s_window, click_config);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = window_load,
    .unload = window_unload,
  });
  window_stack_push(s_window, true);
}

static void deinit(void) {
  sensor_off();
  app_focus_service_unsubscribe();
  light_set_system_color();                   // 백라이트 색을 원래대로 (시스템도 자동으로 되돌리지만 확실히)
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
