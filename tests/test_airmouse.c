// test_airmouse.c — 에어 마우스 계산을 PC에서 시험 (가짜 가속도 값으로)
// 빌드: gcc -O2 -Wall -I src/c tests/test_airmouse.c src/c/airmouse.c -o /tmp/test_airmouse
#include <stdio.h>
#include "airmouse.h"

static int fails = 0;
#define CHECK(cond, msg) do { if (cond) printf("  통과: %s\n", msg); else { printf("  실패: %s\n", msg); fails++; } } while (0)

// n 샘플 동안 같은 값을 넣고 이동량·클릭 합계를 돌려줌
static void feed(AirMouse *m, int n, int x, int y, int z, int *sx, int *sy, int *clicks, int *rclicks) {
  AirMouseOut o;
  for (int i = 0; i < n; i++) {
    if (airmouse_sample(m, x, y, z, &o)) {
      if (sx) *sx += o.dx;
      if (sy) *sy += o.dy;
      if (clicks && o.click == 1) (*clicks)++;
      if (rclicks && o.click == 2) (*rclicks)++;
    }
  }
}

int main(void) {
  AirMouse m = { .speed = AM_SPEED_DEFAULT, .click_level = AM_CLICK_DEFAULT };
  int sx, sy, c, rc;

  printf("[가만히 있으면 안 움직임]\n");
  airmouse_reset(&m);
  sx = sy = c = 0;
  feed(&m, 300, 50, -100, -1000, &sx, &sy, &c, NULL);
  CHECK(m.has_neutral, "0.3초 뒤 기준 자세를 잡음");
  CHECK(sx == 0 && sy == 0 && c == 0, "이동 0, 클릭 0");

  printf("[작게 기울이면 멈춤 구간]\n");
  sx = sy = 0;
  feed(&m, 200, 50 + 40, -100 + 40, -1000, &sx, &sy, NULL, NULL);
  CHECK(sx == 0 && sy == 0, "40mg 기울기는 안 움직임");

  printf("[팔뚝을 들면 위로, 비틀면 오른쪽으로]\n");
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  sx = sy = 0;
  feed(&m, 100, 50 - 230, -100, -1000, &sx, &sy, NULL, NULL);    // x 감소 = 팔뚝 듦
  printf("  1초 이동: (%d, %d)\n", sx, sy);
  CHECK(sy < -300 && sx == 0, "위로 300픽셀 넘게, 좌우는 0");
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  sx = sy = 0;
  feed(&m, 100, 50, -100 - 230, -1000, &sx, &sy, NULL, NULL);    // y 감소 = 12시 쪽이 위로
  CHECK(sx > 300 && sy == 0, "오른쪽으로 300픽셀 넘게, 위아래는 0");

  printf("[작게 기울이면 느리게, 크게 기울이면 빠르게]\n");
  int small = 0, big = 0;
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  feed(&m, 100, 50, -100 - 100, -1000, &small, NULL, NULL, NULL);
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  feed(&m, 100, 50, -100 - 400, -1000, &big, NULL, NULL, NULL);
  printf("  100mg: %d픽셀/초, 400mg: %d픽셀/초\n", small, big);
  CHECK(small > 0 && big > small * 8, "4배 기울이면 8배 넘게 빠름");

  printf("[손목 굽히기(짧은 흔들림) = 왼쪽 클릭, 그 순간 움직임은 버림]\n");
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  sx = sy = c = 0;
  feed(&m, 7, 50, -100 - 300, -1000, &sx, &sy, &c, NULL);        // 기울이며 움직이다가
  feed(&m, 2, 50 + 900, -100 + 1200, -1000 + 900, &sx, &sy, &c, NULL);   // 0.02초 날카로운 흔들림 (약 2500mg)
  feed(&m, 100, 50, -100, -1000, &sx, &sy, &c, NULL);             // 원래 자세로
  printf("  클릭 %d번, 이동 (%d, %d)\n", c, sx, sy);
  CHECK(c == 1, "클릭 한 번");
  CHECK(sx < 10 && sx > -10 && sy == 0, "클릭 순간 움직임이 커서에 거의 안 남음");

  printf("[천천히 기울이는 조종은 클릭이 아님]\n");
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  c = 0;
  for (int i = 0; i <= 50; i++) feed(&m, 2, 50, -100 - i * 8, -1000, NULL, NULL, &c, NULL);   // 1초에 400mg
  feed(&m, 100, 50, -100 - 400, -1000, NULL, NULL, &c, NULL);
  CHECK(c == 0, "클릭 0");

  printf("[오른쪽 클릭 버튼: 누르는 순간 흔들림 버림]\n");
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  sx = sy = rc = 0;
  feed(&m, 5, 50, -100 - 300, -1000, &sx, &sy, NULL, &rc);
  airmouse_right_click(&m);
  feed(&m, 100, 50, -100, -1000, &sx, &sy, NULL, &rc);
  CHECK(rc == 1, "오른쪽 클릭 한 번");
  CHECK(sx == 0, "버튼 누르는 순간 움직임이 커서에 안 남음");

  printf("[멈춤 → 다른 자세에서 다시 시작하면 그 자세가 새 기준]\n");
  airmouse_reset(&m); feed(&m, 50, 50, -100, -1000, NULL, NULL, NULL, NULL);
  airmouse_toggle_pause(&m);
  sx = sy = 0;
  feed(&m, 100, 50 - 500, -100 + 300, -900, &sx, &sy, NULL, NULL);
  CHECK(sx == 0 && sy == 0, "멈춤 중엔 안 움직임");
  airmouse_toggle_pause(&m);
  feed(&m, 100, 50 - 500, -100 + 300, -900, &sx, &sy, NULL, NULL);
  CHECK(sx == 0 && sy == 0, "새 기준 자세에서는 안 움직임");

  printf("결과: %s (실패 %d)\n", fails ? "실패" : "통과", fails);
  return fails ? 2 : 0;
}
