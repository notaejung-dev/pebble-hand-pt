// Hand PT Test — 손 제스처 가속도 기록용 테스트 앱 (Pebble Time 2 / emery)
// 위·아래 버튼: 메뉴 고르기, 가운데 버튼: LIVE(실시간 인식) 시작 또는 2초 기록, 뒤로 버튼: 화면 닫기/앱 종료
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
static int s_live_last = -1;                  // 마지막으로 인식한 제스처 (-1 = 아직 없음, LIVE_SELECT = 선택 버튼)
static int s_live_dist = 0;                   // 그때 기준과의 차이
static int s_live_count = 0;                  // 인식 횟수

// 폰 전송 상태
static int s_send_chunk = -1;                 // 보내는 중인 조각 번호 (-1 = 안 보냄)
static int s_send_label = 0;
static char s_send_status[24] = "";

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

// 조각 하나가 잘 갔으면 다음 조각
static void outbox_sent(DictionaryIterator *it, void *ctx) {
  if (s_send_chunk >= 0) {
    s_send_chunk++;
    send_next_chunk();
  }
}

// 못 보냈으면 포기하고 화면에 표시 (그래프는 그대로 볼 수 있음)
static void outbox_failed(DictionaryIterator *it, AppMessageResult reason, void *ctx) {
  s_send_chunk = -1;
  snprintf(s_send_status, sizeof(s_send_status), "phone FAIL");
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
                     GRect(0, 6, b.size.w, 30), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  const char *big = (s_live_last < 0) ? "..." : (s_live_last == LIVE_SELECT) ? "SELECT" : gesture_name(s_live_last);
  graphics_context_set_text_color(ctx, gesture_color(s_live_last));
  graphics_draw_text(ctx, big, fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD),
                     GRect(0, 74, b.size.w, 50), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  if (s_live_last == LIVE_SELECT) {
    snprintf(line, sizeof(line), "#%d  button", s_live_count);
  } else if (s_live_last >= 0) {
    snprintf(line, sizeof(line), "#%d  dist %d", s_live_count, s_live_dist);
  } else {
    snprintf(line, sizeof(line), "waiting for gesture");
  }
  graphics_context_set_text_color(ctx, GColorDarkGray);
  graphics_draw_text(ctx, line, fonts_get_system_font(FONT_KEY_GOTHIC_18),
                     GRect(0, 136, b.size.w, 22), GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  graphics_draw_text(ctx, "UP: select   BACK: menu", fonts_get_system_font(FONT_KEY_GOTHIC_14),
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
    layer_mark_dirty(s_canvas);
    return;
  }
  if (s_state != STATE_READY) return;
  s_label = (s_label + LABEL_COUNT - 1) % LABEL_COUNT;
  layer_mark_dirty(s_canvas);
}

// 아래: 다음 동작 이름 (대기 화면에서만)
static void down_click(ClickRecognizerRef rec, void *ctx) {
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

static void init(void) {
  // 폰과 메시지 주고받기 준비 (보내는 쪽은 조각 하나가 들어갈 만큼)
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_open(64, 512);

  s_window = window_create();
  window_set_click_config_provider(s_window, click_config);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = window_load,
    .unload = window_unload,
  });
  window_stack_push(s_window, true);
}

static void deinit(void) {
  accel_data_service_unsubscribe();
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
