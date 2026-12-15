// test_gesture.c — PC에서 gesture.c 를 기록 데이터로 시험
// 빌드: gcc -O2 -I src/c tests/test_gesture.c src/c/gesture.c -o /tmp/test_gesture
// 실행: /tmp/test_gesture tests/streams.txt
// 각 기록을 실제 앱처럼 한 샘플씩 넣어 보고, 그 기록 자신은 비교 기준에서 빼고 판단(하나 빼고 시험)
#include <stdio.h>
#include <string.h>
#include "gesture.h"
#include "gesture_templates.h"

#define MAX_SAMPLES 400

int main(int argc, char **argv) {
  FILE *f = fopen(argc > 1 ? argv[1] : "tests/streams.txt", "r");
  if (!f) { printf("입력 파일 없음\n"); return 1; }

  char name[64], label[16];
  int n, tpl_index, total = 0, correct = 0, none_total = 0, none_false = 0, self_zero = 1;
  static int16_t buf[MAX_SAMPLES][3];
  static int16_t last_buf[MAX_SAMPLES][3]; int last_n = 0;

  while (fscanf(f, "%63s %15s %d %d", name, label, &tpl_index, &n) == 4) {
    for (int i = 0; i < n; i++) {
      int x, y, z;
      if (fscanf(f, "%d %d %d", &x, &y, &z) != 3) return 1;
      buf[i][0] = x; buf[i][1] = y; buf[i][2] = z;
    }
    int is_none = strcmp(label, "NONE") == 0;
    if (!is_none) { memcpy(last_buf, buf, sizeof(int16_t) * 3 * n); last_n = n; }   // 내 기준 시험용

    // 1) 자기 자신을 포함해 판단하면 차이가 0이어야 함 (파이썬과 계산이 같다는 확인)
    // 2) 자기 자신을 빼고 판단 (하나 빼고 시험)
    for (int pass = 0; pass < 2; pass++) {
      GestureState s; GestureResult r; gesture_reset(&s);
      int first = -1, first_dist = 0, detections = 0;
      for (int i = 0; i < n; i++) {
        if (gesture_push(&s, buf[i][0], buf[i][1], buf[i][2], &r, (pass == 1 && !is_none) ? tpl_index : -1)) {
          if (first < 0) { first = r.gesture; first_dist = r.distance; }
          detections++;
        }
      }
      if (pass == 0) {
        if (!is_none && first_dist != 0) { self_zero = 0; printf("계산 불일치: %s\n", name); }
        continue;
      }
      if (is_none) {
        none_total++;
        if (detections > 0) { none_false++; printf("잘못 감지: %s NONE -> %s\n", name, gesture_name(first)); }
      } else {
        total++;
        int ok = first >= 0 && strcmp(gesture_name(first), label) == 0;
        correct += ok;
        if (!ok) printf("틀림: %s %s -> %s\n", name, label, first < 0 ? "(감지 없음)" : gesture_name(first));
        if (detections > 1) printf("두 번 감지: %s %s (%d번)\n", name, label, detections);
      }
    }
  }
  // 3) 내 기준 시험: 마지막 제스처 기록의 움직임을 'NONE(무시)' 내 기준으로 넣으면 같은 움직임은 NONE 으로 나와야 함
  int extra_ok = 1;
  if (last_n > 0) {
    GestureState s; GestureResult r; gesture_reset(&s);
    static int16_t extra[1][G_WIN][3]; static uint8_t extra_label[1] = { G_NONE };
    int got = 0;
    for (int i = 0; i < last_n && !got; i++)
      if (gesture_push(&s, last_buf[i][0], last_buf[i][1], last_buf[i][2], &r, -1)) {
        memcpy(extra[0], s.last_win, sizeof(extra[0])); got = 1;
      }
    gesture_set_extra((const int16_t (*)[G_WIN][3])extra, extra_label, 1);
    gesture_reset(&s); int res = -1;
    for (int i = 0; i < last_n; i++)
      if (gesture_push(&s, last_buf[i][0], last_buf[i][1], last_buf[i][2], &r, -1)) { res = r.gesture; break; }
    gesture_set_extra(0, 0, 0);
    extra_ok = got && res == G_NONE;
    printf("내 기준(NONE) 시험: %s\n", extra_ok ? "통과" : "실패");
  }
  printf("파이썬과 계산 일치: %s\n", self_zero ? "예" : "아니오");
  printf("제스처 정답: %d/%d\n", correct, total);
  printf("평소 손짓 잘못 감지: %d/%d\n", none_false, none_total);
  // 통과 기준: 계산 일치, 정답률 95% 이상, 평소 손짓 잘못 감지 0개
  int pass = self_zero && extra_ok && correct * 100 >= total * 95 && none_false == 0;
  printf("결과: %s\n", pass ? "통과" : "실패");
  return pass ? 0 : 2;
}
