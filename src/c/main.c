// Hand PT — 손 제스처 프레젠터 (Pebble Time 2 / emery)
// 위·아래 버튼: 메뉴 고르기, 가운데 버튼: LIVE(실시간 인식) 시작 또는 2초 기록, 뒤로 버튼: 화면 닫기/앱 종료
// LIVE: 인식한 제스처(와 위 버튼 '선택')를 폰 도우미 앱으로 보내면, 도우미가 PC에 방향키·Enter를 보냄
// 기록: 2초 가속도 값을 폰 도우미 앱에 보내 저장 (도우미에서 CSV로 공유)
#include <pebble.h>
#include "gesture.h"

// ── 설정값 ─────────────────────────────────────────────
#define SAMPLE_HZ        100          // 1초에 몇 번 측정할지
#define CAPTURE_SAMPLES  200          // 2초 × 100Hz
#define BATCH_SIZE       10           // 센서가 한 번에 넘겨주는 묶음 크기
#define CHUNK_SAMPLES    40           // 폰으로 한 번에 보낼 샘플 수 (40 × 6바이트 = 240바이트)
#define START_DELAY_MS   300          // 시작 진동이 끝나길 기다리는 시간
#define GRAPH_RANGE_MG   4000         // 그래프 위아래 끝 = ±4000mg (±4G)

// 메뉴 목록: 맨 앞 LIVE는 실시간 인식, 나머지는 기록할 동작 이름
static const char *LABELS[] = { "LIVE", "LEFT", "RIGHT", "UP", "DOWN", "NONE" };
#define LABEL_COUNT 6
#define LABEL_LIVE  0

// 화면 상태
typedef enum { STATE_READY, STATE_WAIT, STATE_RECORDING, STATE_RESULT, STATE_LIVE } AppState;

// ── 전역 변수 ──────────────────────────────────────────
static Window *s_window;
static Layer *s_canvas;
static AppState s_state = STATE_READY;
static int s_label = 0;                       // 지금 고른 동작 번호
static int s_counts[LABEL_COUNT];             // 동작별 기록 횟수
static int16_t s_buf[CAPTURE_SAMPLES][3];     // 기록한 x, y, z 값 (mg 단위)
static int s_n = 0;                           // 지금까지 모은 샘플 수
static uint32_t s_cap_id = 0;                 // 기록 번호 (폰에서 구분용)

// 실시간 인식 상태
static GestureState s_gesture;
#define LIVE_SELECT G_COUNT                    // LIVE 화면에서 위 버튼으로 낸 '선택' 표시용 번호
#define LIVE_PREV   (G_COUNT + 1)              // LIVE 화면에서 아래 버튼으로 낸 '이전' 표시용 번호
static int s_live_last = -1;                  // 마지막으로 인식한 제스처 (-1 = 아직 없음, LIVE_SELECT = 선택 버튼)
static int s_live_dist = 0;                   // 그때 기준과의 차이
static int s_live_count = 0;                  // 인식 횟수

// 폰 전송 상태
static int s_send_chunk = -1;                 // 보내는 중인 조각 번호 (-1 = 안 보냄)
static int s_send_label = 0;
static char s_send_status[24] = "";

// 폰 도우미 상태 (도우미가 STATUS/NAME 으로 알려 줌)
static int s_phone_status = -1;               // -1 모름, 0 도우미 꺼짐, 1 PC 연결됨, 2 PC 연결 안 됨, 3 블루투스 문제
static char s_phone_name[72] = "";            // PC 이름 또는 짧은 안내 (도우미가 보낸 글, 한글 20자까지)

// 도우미로 보낼 짧은 메시지 대기열 (제스처 0~3, 선택 4, 인사 MSG_HELLO)
#define MSG_SELECT 4
#define MSG_HELLO  100
#define Q_MAX      8
static uint8_t s_q[Q_MAX];
static int s_q_len = 0;
static bool s_q_busy = false;                 // 대기열 맨 앞 메시지를 보내는 중

// 대기열 맨 앞을 보냄 (기록 전송 중이거나 이미 보내는 중이면 기다림)
static void pump_queue(void) {
  if (s_send_chunk >= 0 || s_q_busy || s_q_len == 0) return;
  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;
  if (s_q[0] == MSG_HELLO) dict_write_uint8(it, MESSAGE_KEY_CMD, 1);
  else dict_write_uint8(it, MESSAGE_KEY_GESTURE, s_q[0]);
  if (app_message_outbox_send() == APP_MSG_OK) s_q_busy = true;
}

// 대기열 맨 앞 지우기
static void queue_pop(void) {
  if (s_q_len == 0) return;
  for (int i = 1; i < s_q_len; i++) s_q[i - 1] = s_q[i];
  s_q_len--;
}

// 대기열에 넣고 보내기 (가득 차면 가장 오래된 것을 버림)
static void queue_push(uint8_t v) {
  if (s_q_len == Q_MAX) {
    if (s_q_busy) return;                     // 보내는 중인 것은 지우지 않음
    queue_pop();
  }
  s_q[s_q_len++] = v;
  pump_queue();
}

// ── 폰으로 기록 보내기 ─────────────────────────────────
// 기록 한 개를 CHUNK_SAMPLES씩 잘라서 차례로 보냄
static void send_next_chunk(void) {
  int total = (s_n + CHUNK_SAMPLES - 1) / CHUNK_SAMPLES;
  if (s_send_chunk < 0 || s_send_chunk >= total) {
    s_send_chunk = -1;
    snprintf(s_send_status, sizeof(s_send_status), "phone OK");
    layer_mark_dirty(s_canvas);
    return;
  }
  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;

  int start = s_send_chunk * CHUNK_SAMPLES;
  int count = s_n - start;
  if (count > CHUNK_SAMPLES) count = CHUNK_SAMPLES;

  dict_write_uint32(it, MESSAGE_KEY_CAP_ID, s_cap_id);
  dict_write_cstring(it, MESSAGE_KEY_LABEL, LABELS[s_send_label]);
  dict_write_int32(it, MESSAGE_KEY_CHUNK_INDEX, s_send_chunk);
  dict_write_int32(it, MESSAGE_KEY_CHUNK_TOTAL, total);
  dict_write_data(it, MESSAGE_KEY_DATA, (uint8_t *)&s_buf[start][0], count * 3 * sizeof(int16_t));
  app_message_outbox_send();
}

// 보낸 것이 도착함: 기록 조각이면 다음 조각, 짧은 메시지면 대기열 다음 것
static void outbox_sent(DictionaryIterator *it, void *ctx) {
  if (s_send_chunk >= 0) {
    s_send_chunk++;
    send_next_chunk();
    if (s_send_chunk < 0) pump_queue();       // 기록 전송이 끝났으면 밀린 메시지 보내기
    return;
  }
  if (s_q_busy) {
    s_q_busy = false;
    queue_pop();
    pump_queue();
  }
}

// 못 보냄: 기록은 포기하고 표시 (그래프는 그대로 볼 수 있음), 짧은 메시지는 버리고 '폰 응답 없음' 표시
static void outbox_failed(DictionaryIterator *it, AppMessageResult reason, void *ctx) {
  if (s_send_chunk >= 0) {
    s_send_chunk = -1;
    snprintf(s_send_status, sizeof(s_send_status), "phone FAIL");
  } else if (s_q_busy) {
    s_q_busy = false;
    queue_pop();
    s_phone_status = 0;
    snprintf(s_phone_name, sizeof(s_phone_name), "폰 도우미 응답 없음");
  }
  layer_mark_dirty(s_canvas);
  pump_queue();
}

// 도우미가 보낸 상태 받기
static void inbox_received(DictionaryIterator *it, void *ctx) {
  Tuple *st = dict_find(it, MESSAGE_KEY_STATUS);
  if (st) s_phone_status = st->value->uint8;
  Tuple *nm = dict_find(it, MESSAGE_KEY_NAME);
  if (nm) snprintf(s_phone_name, sizeof(s_phone_name), "%s", nm->value->cstring);
  layer_mark_dirty(s_canvas);
}

// ── 가속도 기록 ────────────────────────────────────────
// 센서가 묶음으로 넘겨준 값을 버퍼에 쌓고, 2초가 차면 끝냄
static void live_samples(AccelData *data, uint32_t num);

static void accel_handler(AccelData *data, uint32_t num) {
  if (s_state == STATE_LIVE) { live_samples(data, num); return; }
  if (s_state != STATE_RECORDING) return;
  for (uint32_t i = 0; i < num && s_n < CAPTURE_SAMPLES; i++) {
    s_buf[s_n][0] = data[i].x;
    s_buf[s_n][1] = data[i].y;
    s_buf[s_n][2] = data[i].z;
    s_n++;
  }
  if (s_n >= CAPTURE_SAMPLES) {
    // 기록 끝: 센서 끄고, 진동 두 번, 결과 화면으로
    accel_data_service_unsubscribe();
    s_state = STATE_RESULT;
    s_counts[s_label]++;
    s_cap_id++;
    vibes_double_pulse();
    // 폰으로 전송 시작
    s_send_label = s_label;
    s_send_chunk = 0;
    snprintf(s_send_status, sizeof(s_send_status), "sending...");
    send_next_chunk();
  }
  layer_mark_dirty(s_canvas);
}

// 시작 진동이 끝난 뒤 실제 기록 시작
static void start_recording(void *ctx) {
  s_n = 0;
  s_state = STATE_RECORDING;
  accel_data_service_subscribe(BATCH_SIZE, accel_handler);
  accel_service_set_sampling_rate(ACCEL_SAMPLING_100HZ);
  layer_mark_dirty(s_canvas);
}

// ── 실시간 인식 ────────────────────────────────────────
// 센서 값을 인식기에 하나씩 넣고, 제스처가 판단되면 화면 표시 + 짧은 진동
static void live_samples(AccelData *data, uint32_t num) {
  for (uint32_t i = 0; i < num; i++) {
    GestureResult r;
    if (gesture_push(&s_gesture, data[i].x, data[i].y, data[i].z, &r, -1)) {
      s_live_last = r.gesture;
      s_live_dist = r.distance;
      s_live_count++;
      vibes_short_pulse();
      queue_push((uint8_t)r.gesture);         // 도우미 → PC 방향키
      layer_mark_dirty(s_canvas);
    }
  }
}

// LIVE 시작: 인식기 비우고 센서를 계속 켜 둠
static void start_live(void) {
  gesture_reset(&s_gesture);
  s_live_last = -1;
  s_live_count = 0;
  s_state = STATE_LIVE;
  queue_push(MSG_HELLO);                      // 도우미에게 인사 → PC 연결 상태를 알려 줌
  accel_data_service_subscribe(BATCH_SIZE, accel_handler);
  accel_service_set_sampling_rate(ACCEL_SAMPLING_100HZ);
  layer_mark_dirty(s_canvas);
}

// LIVE 끝: 센서 끄고 메뉴로
static void stop_live(void) {
  accel_data_service_unsubscribe();
  s_state = STATE_READY;
  layer_mark_dirty(s_canvas);
}

// ── 화면 그리기 ────────────────────────────────────────
// 값(mg)을 그래프 영역의 y 좌표로 바꿈
static int value_to_y(int v, GRect r) {
  if (v > GRAPH_RANGE_MG) v = GRAPH_RANGE_MG;
  if (v < -GRAPH_RANGE_MG) v = -GRAPH_RANGE_MG;
  int mid = r.origin.y + r.size.h / 2;
  return mid - (v * (r.size.h / 2)) / GRAPH_RANGE_MG;
}

// 한 축의 꺾은선을 그림
static void draw_axis(GContext *ctx, GRect r, int axis, GColor color) {
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, 1);
  for (int i = 1; i < s_n; i++) {
    int x0 = r.origin.x + ((i - 1) * r.size.w) / CAPTURE_SAMPLES;
    int x1 = r.origin.x + (i * r.size.w) / CAPTURE_SAMPLES;
    graphics_draw_line(ctx,
      GPoint(x0, value_to_y(s_buf[i - 1][axis], r)),
      GPoint(x1, value_to_y(s_buf[i][axis], r)));
  }
}

// 한 축에서 절댓값이 가장 큰 값을 부호와 함께 돌려줌
static int peak_of(int axis) {
  int best = 0;
  for (int i = 0; i < s_n; i++) {
    int v = s_buf[i][axis];
    if (abs(v) > abs(best)) best = v;
  }
  return best;
}

// 결과 화면: 위에 동작 이름, 가운데 X(빨강)·Y(초록)·Z(파랑) 그래프, 아래 최대값
static void draw_result(GContext *ctx, GRect b) {
  char line[40];
  GFont small = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);

  snprintf(line, sizeof(line), "%s #%d  %s", LABELS[s_send_label], s_counts[s_send_label], s_send_status);
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, line, small, GRect(4, 0, b.size.w - 8, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);

  GRect g = GRect(0, 26, b.size.w, 150);
  // 0 기준선과 ±1G 보조선
  graphics_context_set_stroke_color(ctx, GColorLightGray);
  graphics_draw_line(ctx, GPoint(0, value_to_y(1000, g)), GPoint(b.size.w, value_to_y(1000, g)));
  graphics_draw_line(ctx, GPoint(0, value_to_y(-1000, g)), GPoint(b.size.w, value_to_y(-1000, g)));
  graphics_context_set_stroke_color(ctx, GColorDarkGray);
  graphics_draw_line(ctx, GPoint(0, value_to_y(0, g)), GPoint(b.size.w, value_to_y(0, g)));

  draw_axis(ctx, g, 0, GColorRed);
  draw_axis(ctx, g, 1, GColorIslamicGreen);
  draw_axis(ctx, g, 2, GColorBlue);

  // 축별 최대값 (색깔 맞춰서)
  int px = peak_of(0), py = peak_of(1), pz = peak_of(2);
  int y0 = 180;
  snprintf(line, sizeof(line), "X %d", px);
  graphics_context_set_text_color(ctx, GColorRed);
  graphics_draw_text(ctx, line, small, GRect(2, y0, 66, 22), GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  snprintf(line, sizeof(line), "Y %d", py);
  graphics_context_set_text_color(ctx, GColorIslamicGreen);
  graphics_draw_text(ctx, line, small, GRect(68, y0, 66, 22), GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  snprintf(line, sizeof(line), "Z %d", pz);
  graphics_context_set_text_color(ctx, GColorBlue);
  graphics_draw_text(ctx, line, small, GRect(134, y0, 66, 22), GTextOverflowModeFill, GTextAlignmentLeft, NULL);

  graphics_context_set_text_color(ctx, GColorDarkGray);
  graphics_draw_text(ctx, "SELECT: again  BACK: menu", fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(0, 206, b.size.w, 20), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

// 대기 화면: 고른 동작 이름을 크게, 사용법을 작게
static void draw_ready(GContext *ctx, GRect b) {
  char line[32];
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, "Hand PT Test", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                     GRect(0, 6, b.size.w, 30), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  graphics_context_set_text_color(ctx, GColorBlue);
  graphics_draw_text(ctx, LABELS[s_label], fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD),
                     GRect(0, 66, b.size.w, 50), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  if (s_label == LABEL_LIVE) {
    snprintf(line, sizeof(line), "real-time test");
  } else {
    snprintf(line, sizeof(line), "recorded: %d", s_counts[s_label]);
  }
  graphics_context_set_text_color(ctx, GColorDarkGray);
  graphics_draw_text(ctx, line, fonts_get_system_font(FONT_KEY_GOTHIC_18),
                     GRect(0, 122, b.size.w, 22), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, (s_label == LABEL_LIVE) ? "UP/DOWN: menu\nSELECT: start" : "UP/DOWN: menu\nSELECT: record 2s",
                     fonts_get_system_font(FONT_KEY_GOTHIC_18),
                     GRect(0, 160, b.size.w, 44), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

// 기록 중 화면: 크게 "GO!"와 진행 막대
static void draw_recording(GContext *ctx, GRect b) {
  const char *msg = (s_state == STATE_WAIT) ? "READY" : "GO!";
  graphics_context_set_text_color(ctx, GColorRed);
  graphics_draw_text(ctx, msg, fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD),
                     GRect(0, 70, b.size.w, 50), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
  graphics_draw_text(ctx, LABELS[s_label], fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                     GRect(0, 130, b.size.w, 30), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
  int w = (s_n * (b.size.w - 20)) / CAPTURE_SAMPLES;
  graphics_context_set_fill_color(ctx, GColorRed);
  graphics_fill_rect(ctx, GRect(10, 180, w, 10), 0, GCornerNone);
}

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

// LIVE 화면: 마지막 인식 결과를 크게, 차이값과 횟수를 작게
static void draw_live(GContext *ctx, GRect b) {
  char line[32];
  graphics_context_set_text_color(ctx, GColorDarkGray);
  graphics_draw_text(ctx, "LIVE", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                     GRect(0, 2, b.size.w, 30), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  // PC 연결 상태 (초록 = 연결됨, 빨강 = 문제)
  const char *pc = s_phone_name[0] ? s_phone_name : "폰 도우미 연결 중...";
  graphics_context_set_text_color(ctx, s_phone_status == 1 ? GColorIslamicGreen
                                       : (s_phone_status < 0 ? GColorDarkGray : GColorRed));
  graphics_draw_text(ctx, pc, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(4, 32, b.size.w - 8, 24), GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

  const char *big = (s_live_last < 0) ? "..." : (s_live_last == LIVE_SELECT) ? "SELECT" : (s_live_last == LIVE_PREV) ? "PREV" : gesture_name(s_live_last);
  graphics_context_set_text_color(ctx, gesture_color(s_live_last));
  graphics_draw_text(ctx, big, fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD),
                     GRect(0, 74, b.size.w, 50), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  if (s_live_last == LIVE_SELECT || s_live_last == LIVE_PREV) {
    snprintf(line, sizeof(line), "#%d  button", s_live_count);
  } else if (s_live_last >= 0) {
    snprintf(line, sizeof(line), "#%d  dist %d", s_live_count, s_live_dist);
  } else {
    snprintf(line, sizeof(line), "waiting for gesture");
  }
  graphics_context_set_text_color(ctx, GColorDarkGray);
  graphics_draw_text(ctx, line, fonts_get_system_font(FONT_KEY_GOTHIC_18),
                     GRect(0, 136, b.size.w, 22), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  graphics_draw_text(ctx, "UP:select  DOWN:prev  BACK:menu", fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(0, 206, b.size.w, 20), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

// 상태에 맞는 화면 그리기
static void canvas_update(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  switch (s_state) {
    case STATE_READY:     draw_ready(ctx, b); break;
    case STATE_WAIT:
    case STATE_RECORDING: draw_recording(ctx, b); break;
    case STATE_RESULT:    draw_result(ctx, b); break;
    case STATE_LIVE:      draw_live(ctx, b); break;
  }
}

// ── 버튼 처리 ──────────────────────────────────────────
// 가운데: 기록 시작 (기록 중이거나 폰 전송 중이면 무시)
static void select_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == STATE_WAIT || s_state == STATE_RECORDING || s_state == STATE_LIVE) return;
  if (s_send_chunk >= 0) return;
  if (s_state == STATE_READY && s_label == LABEL_LIVE) { start_live(); return; }
  if (s_state == STATE_RESULT && s_label == LABEL_LIVE) return;
  s_state = STATE_WAIT;
  vibes_short_pulse();
  app_timer_register(START_DELAY_MS, start_recording, NULL);
  layer_mark_dirty(s_canvas);
}

// 위: LIVE 화면에서는 '선택', 대기 화면에서는 이전 메뉴
static void up_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == STATE_LIVE) {
    s_live_last = LIVE_SELECT;
    s_live_count++;
    vibes_short_pulse();
    queue_push(MSG_SELECT);                   // 도우미 → PC Enter
    layer_mark_dirty(s_canvas);
    return;
  }
  if (s_state != STATE_READY) return;
  s_label = (s_label + LABEL_COUNT - 1) % LABEL_COUNT;
  layer_mark_dirty(s_canvas);
}

// 아래: LIVE 화면에서는 '이전'(PC에 ← 키), 대기 화면에서는 다음 메뉴
static void down_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == STATE_LIVE) {
    s_live_last = LIVE_PREV;
    s_live_count++;
    vibes_short_pulse();
    queue_push(G_LEFT);                       // 도우미 → PC ← 키 (파워포인트 이전 슬라이드)
    layer_mark_dirty(s_canvas);
    return;
  }
  if (s_state != STATE_READY) return;
  s_label = (s_label + 1) % LABEL_COUNT;
  layer_mark_dirty(s_canvas);
}

// 뒤로: 결과 화면이면 대기 화면으로, 대기 화면이면 앱 종료
static void back_click(ClickRecognizerRef rec, void *ctx) {
  if (s_state == STATE_LIVE) {
    stop_live();
  } else if (s_state == STATE_RESULT) {
    s_state = STATE_READY;
    layer_mark_dirty(s_canvas);
  } else if (s_state == STATE_READY) {
    window_stack_pop_all(true);
  }
}

static void click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_single_click_subscribe(BUTTON_ID_UP, up_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click);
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
  // 앱이 켜져 있는 동안 백라이트 빛을 없앰: 손목을 흔들어 불이 켜져도 색을 검정으로 칠해 빛이 안 나게 함
  // (백라이트를 강제로 끄는 기능은 SDK에 없음. 컬러 백라이트 시계에서만 효과, 앱을 나가면 시스템이 원래 색으로 되돌림)
  light_set_color_rgb888(0x000000);
  app_focus_service_subscribe(focus_handler);

  // 폰과 메시지 주고받기 준비 (보내는 쪽은 조각 하나가 들어갈 만큼)
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_register_inbox_received(inbox_received);
  app_message_open(192, 512);

  s_window = window_create();
  window_set_click_config_provider(s_window, click_config);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = window_load,
    .unload = window_unload,
  });
  window_stack_push(s_window, true);
}

static void deinit(void) {
  app_focus_service_unsubscribe();
  light_set_system_color();                   // 백라이트 색을 원래대로 (시스템도 자동으로 되돌리지만 확실히)
  accel_data_service_unsubscribe();
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
