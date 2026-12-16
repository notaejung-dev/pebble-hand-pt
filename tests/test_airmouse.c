// test_airmouse.c — 자이로 에어 마우스 계산을 PC에서 시험 (가짜 자이로·가속도 값으로)
// 빌드: gcc -O2 -Wall -I src/c tests/test_airmouse.c src/c/airmouse.c -o /tmp/test_airmouse
#include <stdio.h>
#include "airmouse.h"

static int fails = 0;
// 다른 축 이동이 주 이동의 10% 아래인지 (시험용 시계가 6°쯤 기울어 있어 그만큼은 섞임)
#define SMALL_VS(a, main) (((a) < 0 ? -(a) : (a)) * 10 < ((main) < 0 ? -(main) : (main)))
#define CHECK(cond, msg) do { if (cond) printf("  통과: %s\n", msg); else { printf("  실패: %s\n", msg); fails++; } } while (0)

// 시계를 가만히 둔 가속도 (화면이 위)
#define AX 50
#define AY -100
#define AZ -1000
// 자이로 영점 치우침 (센서마다 조금씩 있음, 1000분의 1도/초)
#define BX 300
#define BY -200
#define BZ 150

typedef struct { int sx, sy, clicks, rclicks; } Sum;

// n 샘플(0.01초씩) 동안 같은 자이로·가속도 값을 넣고 이동량·클릭 합계를 쌓음
static void feed(AirMouse *m, int n, int gx, int gy, int gz, int ax, int ay, int az, Sum *s) {
  AirMouseOut o;
  for (int i = 0; i < n; i++) {
    airmouse_accel(m, ax, ay, az);
    if (airmouse_gyro(m, gx, gy, gz, &o) && s) {
      s->sx += o.dx;
      s->sy += o.dy;
      if (o.click == 1) s->clicks++;
      if (o.click == 2) s->rclicks++;
    }
  }
}

// 가만히 0.5초 (영점 잡기)
static void settle(AirMouse *m) {
  airmouse_reset(m);
  feed(m, 50, BX, BY, BZ, AX, AY, AZ, NULL);
}

int main(void) {
  // 아래 시험들은 가속 켬·대각선 허용(예전 방식) 기준. 가속 없음·가로세로만은 맨 끝에서 따로 시험
  AirMouse m = { .speed = AM_SPEED_DEFAULT, .click_level = AM_CLICK_DEFAULT, .axis = AM_AXIS_DEFAULT, .accel = 1, .straight = 0 };
  Sum s;

  printf("[가만히 있으면 안 움직임 (자이로 영점 치우침이 있어도)]\n");
  airmouse_reset(&m);
  s = (Sum){0};
  feed(&m, 300, BX, BY, BZ, AX, AY, AZ, &s);
  CHECK(m.has_neutral, "0.3초 뒤 영점을 잡음");
  CHECK(s.sx == 0 && s.sy == 0 && s.clicks == 0, "3초 동안 이동 0, 클릭 0");

  printf("[켜자마자 팔을 드는 중이었어도, 멈춘 뒤 값으로 영점을 잡아 커서가 안 흐름]\n");
  airmouse_reset(&m);
  feed(&m, 40, BX, BY + 40000, BZ, AX, AY, AZ, NULL);   // 0.4초 동안 팔을 드는 중 (40도/초)
  feed(&m, 100, BX, BY, BZ, AX, AY, AZ, NULL);          // 멈추고 1초
  s = (Sum){0};
  feed(&m, 300, BX, BY, BZ, AX, AY, AZ, &s);            // 가만히 3초
  printf("  가만히 3초: (%d, %d)\n", s.sx, s.sy);
  CHECK(m.has_neutral && s.sx == 0 && s.sy == 0, "커서가 흐르지 않음");

  printf("[쓰는 동안 자이로 영점이 틀어져도, 가만히 있으면 다시 잡혀서 흐름이 멈춤]\n");
  settle(&m);
  feed(&m, 60, BX, BY - 3000, BZ, AX, AY, AZ, NULL);    // 영점이 3도/초 틀어짐 (위아래 쪽) → 0.6초 안에 다시 잡힘
  s = (Sum){0};
  feed(&m, 300, BX, BY - 3000, BZ, AX, AY, AZ, &s);
  printf("  그 뒤 3초: (%d, %d), 다시 잡은 횟수 %u\n", s.sx, s.sy, (unsigned)m.rezero_count);
  CHECK(s.sx == 0 && s.sy == 0 && m.rezero_count > 0, "다시 잡은 뒤로는 안 흐름");

  printf("[천천히 꾸준히 10도/초로 돌리는 건 영점으로 오해하지 않음]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 200, BX, BY, BZ + 10000, AX, AY, AZ, &s);
  printf("  2초 동안: (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx < -300, "계속 움직임");

  printf("[영점 다시 잡기 버튼]\n");
  settle(&m);
  airmouse_rezero(&m);
  CHECK(!m.has_neutral, "누르면 새 영점을 기다림");
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, NULL);
  CHECK(m.has_neutral, "0.5초 가만히 있으면 다시 잡힘");

  printf("[손떨림 정도(1도/초)는 크게 줄어 거의 안 움직임 (잘라 내지 않고 줄임)]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 200, BX + 1000, BY - 1000, BZ + 1000, AX, AY, AZ, &s);
  printf("  2초 동안: (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx > -15 && s.sx < 15 && s.sy > -15 && s.sy < 15, "1도/초 회전은 15픽셀 안쪽");

  printf("[느린 미세 조정(7도/초)은 부드럽게 하되 버리지 않음: 멈추면 0.3초 안에 다 나옴]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX, BY, BZ + 7000, AX, AY, AZ, &s);     // 7도/초로 1초
  feed(&m, 40, BX, BY, BZ, AX, AY, AZ, &s);             // 멈추고 0.4초 (늦춰 둔 것·모아 둔 것까지)
  int fine_x = s.sx;
  feed(&m, 100, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  7도/초 1초: %d px, 그 뒤 1초 더: %d px\n", fine_x, s.sx - fine_x);
  CHECK(fine_x < -100 && s.sx == fine_x, "움직임이 남고, 멈춘 뒤엔 더 안 나옴");

  printf("[화면이 위를 볼 때: Z축으로 돌리면 좌우, Y축으로 돌리면 위아래 (자동 축)]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX, BY, BZ + 20000, AX, AY, AZ, &s);     // Z축 + 방향 20도/초로 1초
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);              // 멈춤 (늦춰 둔 이동량 내보내기)
  printf("  Z +20도/초 1초: (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx < -300 && SMALL_VS(s.sy, s.sx), "왼쪽으로 300픽셀 넘게, 위아래는 10% 아래 (시계가 조금 기울어진 만큼만)");
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX, BY + 20000, BZ, AX, AY, AZ, &s);
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  Y +20도/초 1초: (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sy > 300 && SMALL_VS(s.sx, s.sy), "아래로 300픽셀 넘게, 좌우는 10% 아래");

  printf("[손을 멈추면 커서도 바로 멈춤 (가속도 방식과 다른 점)]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY, BZ + 20000, AX, AY, AZ, NULL);
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, NULL);            // 늦춰 둔 것까지 다 나감
  feed(&m, 200, BX, BY, BZ, AX, AY, AZ, &s);
  CHECK(s.sx == 0 && s.sy == 0, "멈춘 뒤 2초 동안 이동 0");

  printf("[같은 각도라도 빨리 돌리면 더 멀리]\n");
  Sum slow = {0}, fast = {0};
  settle(&m);
  feed(&m, 100, BX, BY, BZ + 10000, AX, AY, AZ, &slow);  // 10도/초로 1초 = 10도
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &slow);
  settle(&m);
  feed(&m, 10, BX, BY, BZ + 100000, AX, AY, AZ, &fast);  // 100도/초로 0.1초 = 10도
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &fast);
  printf("  10도를 천천히: %d픽셀, 빠르게: %d픽셀\n", -slow.sx, -fast.sx);
  CHECK(-slow.sx > 100 && -fast.sx * 10 > -slow.sx * 15 && -fast.sx <= -slow.sx * 2, "빠르게 돌리면 1.5~2배 멀리 (권장대로 2배에서 멈춤)");

  printf("[축 잇기 방법 바꾸기]\n");
  m.axis = 2;   // 좌우 Z, 위아래 X (고정)
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX + 20000, BY + 20000, BZ, AX, AY, AZ, &s);
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);
  CHECK(s.sy > 300 && s.sx == 0, "2번 방법: X축 회전이 위아래, Y축 회전은 무시");
  m.axis = AM_AXIS_DEFAULT;

  printf("[손목을 세워 찼을 때(엄지가 위, 화면이 옆)도 같은 손짓 = 같은 커서 방향 (자동 축)]\n");
  // 이때 중력은 시계 -Y 쪽: 몸을 오른쪽으로 돌리는 회전 = -Y축 회전, 팔을 아래로 숙이는 회전 = -Z축 회전
  airmouse_reset(&m);
  feed(&m, 50, BX, BY, BZ, 50, -1000, -100, NULL);
  s = (Sum){0};
  feed(&m, 100, BX, BY - 20000, BZ, 50, -1000, -100, &s);
  feed(&m, 30, BX, BY, BZ, 50, -1000, -100, &s);
  printf("  오른쪽으로 돌림: (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx > 300 && SMALL_VS(s.sy, s.sx), "커서 오른쪽, 위아래는 10% 아래");
  airmouse_reset(&m);
  feed(&m, 50, BX, BY, BZ, 50, -1000, -100, NULL);
  s = (Sum){0};
  feed(&m, 100, BX, BY, BZ - 20000, 50, -1000, -100, &s);
  feed(&m, 30, BX, BY, BZ, 50, -1000, -100, &s);
  printf("  아래로 숙임: (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sy > 300 && SMALL_VS(s.sx, s.sy), "커서 아래, 좌우는 10% 아래");
  printf("[손을 앞으로 내밀어 시계가 비스듬히 기운 자세 (태정님 자세)]\n");
  // 중력(아래) = (-200, -680, -700) mg: 손목이 45도쯤 기울고 팔이 조금 들림
  // 오른쪽으로 돌림 = 아래 방향 축 회전 20도/초, 아래로 숙임 = (팔뚝 X × 아래) 축 회전 20도/초
  {
    const int GX = -200, GY = -680, GZ = -700;     // 길이 약 1000
    // X × 아래 = (0, -GZ, GY) = (0, 700, -680), 길이 약 976
    airmouse_reset(&m);
    feed(&m, 50, BX, BY, BZ, GX, GY, GZ, NULL);
    s = (Sum){0};
    feed(&m, 100, BX + GX * 20, BY + GY * 20, BZ + GZ * 20, GX, GY, GZ, &s);
    feed(&m, 30, BX, BY, BZ, GX, GY, GZ, &s);
    printf("  오른쪽으로 돌림: (%d, %d)\n", s.sx, s.sy);
    CHECK(s.sx > 300 && SMALL_VS(s.sy, s.sx), "커서 오른쪽, 위아래는 10% 아래");
    airmouse_reset(&m);
    feed(&m, 50, BX, BY, BZ, GX, GY, GZ, NULL);
    s = (Sum){0};
    feed(&m, 100, BX, BY + 700 * 20000 / 976, BZ - 680 * 20000 / 976, GX, GY, GZ, &s);
    feed(&m, 30, BX, BY, BZ, GX, GY, GZ, &s);
    printf("  아래로 숙임: (%d, %d)\n", s.sx, s.sy);
    CHECK(s.sy > 300 && SMALL_VS(s.sx, s.sy), "커서 아래, 좌우는 10% 아래");
  }
  printf("[팔을 휘두를 때 생기는 가속(옆으로 0.5g)이 섞여도 좌우 손짓은 좌우로 (상보 필터)]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY, BZ - 30000, AX + 500, AY, AZ, &s);   // 오른쪽으로 30도/초 + 옆으로 0.5g 가속
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx > 300 && SMALL_VS(s.sy, s.sx), "커서 오른쪽, 위아래는 10% 아래");

  printf("[화면이 위를 볼 때 같은 손짓 비교]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX, BY, BZ - 20000, AX, AY, AZ, &s);   // 오른쪽으로 돌림 = 이때는 -Z축 회전
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);
  CHECK(s.sx > 300, "오른쪽으로 돌리면 커서 오른쪽");
  printf("[팔뚝 비틀기(X축 회전)는 자동 축에서 커서를 안 움직임]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX + 30000, BY, BZ, AX, AY, AZ, &s);
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  비틀기: (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx > -40 && s.sx < 40 && s.sy > -40 && s.sy < 40, "거의 안 움직임");

  printf("[손목 굽히기(짧은 흔들림) = 왼쪽 클릭, 그 순간 움직임은 버림]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 7, BX, BY, BZ, AX, AY, AZ, &s);
  feed(&m, 3, BX + 150000, BY - 80000, BZ + 60000, AX + 900, AY + 1200, AZ + 900, &s);  // 0.03초 휙 + 흔들림
  feed(&m, 100, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  클릭 %d번, 이동 (%d, %d)\n", s.clicks, s.sx, s.sy);
  CHECK(s.clicks == 1, "클릭 한 번");
  CHECK(s.sx == 0 && s.sy == 0, "클릭 순간 움직임이 커서에 안 남음");

  printf("[커서를 옮겨 놓고 손목을 튕기면, 튕기기 전 자리에서 클릭 (좌표 흔들림 되돌림)]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY, BZ - 20000, AX, AY, AZ, &s);     // 오른쪽으로 0.5초 옮김
  feed(&m, 40, BX, BY, BZ, AX, AY, AZ, &s);             // 멈춤 0.4초
  int px = s.sx, py = s.sy;
  feed(&m, 8, BX + 30000, BY + 40000, BZ - 30000, AX, AY, AZ, &s);   // 튕기기 직전 0.08초: 손이 먼저 움직임
  feed(&m, 3, BX + 150000, BY - 80000, BZ + 60000, AX + 900, AY + 1200, AZ + 900, &s);  // 튕김
  feed(&m, 100, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  튕기기 전 (%d, %d) → 클릭 뒤 (%d, %d), 클릭 %d번\n", px, py, s.sx, s.sy, s.clicks);
  CHECK(s.clicks == 1, "클릭 한 번");
  CHECK(s.sx == px && s.sy == py, "클릭 자리 = 튕기기 전 자리");

  printf("[천천히 돌리는 조종은 클릭이 아님]\n");
  settle(&m);
  s = (Sum){0};
  for (int i = 0; i <= 50; i++) feed(&m, 2, BX, BY, BZ + 30000, AX, AY - i * 8, AZ, &s);
  CHECK(s.clicks == 0, "클릭 0");

  printf("[오른쪽 클릭 버튼: 누르는 순간 흔들림 버림]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 5, BX, BY, BZ + 30000, AX, AY, AZ, &s);
  airmouse_right_click(&m);
  feed(&m, 100, BX, BY, BZ, AX, AY, AZ, &s);
  CHECK(s.rclicks == 1, "오른쪽 클릭 한 번");
  CHECK(s.sx == 0, "버튼 누르는 순간 움직임이 커서에 안 남음");

  printf("[멈춤 중에는 돌려도 안 움직이고, 다시 시작하면 그때부터 움직임]\n");
  settle(&m);
  airmouse_toggle_pause(&m);
  s = (Sum){0};
  feed(&m, 100, BX, BY, BZ + 30000, AX, AY, AZ, &s);
  CHECK(s.sx == 0 && s.sy == 0, "멈춤 중엔 안 움직임");
  airmouse_toggle_pause(&m);
  feed(&m, 100, BX, BY, BZ + 30000, AX, AY, AZ, &s);
  CHECK(s.sx < -100, "다시 시작하면 움직임");

  // ── 가속 없음 ──
  m.accel = 0;
  m.straight = 0;

  printf("[가속 없음: 같은 각도면 천천히 돌리든 빨리 돌리든 같은 거리]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX, BY, BZ + 20000, AX, AY, AZ, &s);   // 20도/초로 1초 = 20도
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  int slow_x = s.sx;
  settle(&m);
  s = (Sum){0};
  feed(&m, 25, BX, BY, BZ + 80000, AX, AY, AZ, &s);    // 80도/초로 0.25초 = 20도
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  천천히 20도: %d px, 빨리 20도: %d px\n", slow_x, s.sx);
  CHECK(slow_x < -300 && s.sx - slow_x < 40 && slow_x - s.sx < 40, "거리가 거의 같음");

  // ── 가로·세로로만 ──
  m.straight = 1;

  printf("[가로·세로만: 비스듬히 돌려도 큰 쪽(가로)으로만 움직임]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY + 15000, BZ + 30000, AX, AY, AZ, &s);  // 좌우 30도/초 + 위아래 15도/초
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx < -200 && s.sy == 0, "가로로만 움직임");

  printf("[가로·세로만: 위아래가 크면 세로로만]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY + 30000, BZ - 12000, AX, AY, AZ, &s);
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sy > 200 && s.sx == 0, "세로로만 움직임");

  printf("[가로·세로만: 가로로 움직이는 중 살짝 위아래로 흔들려도 가로 유지]\n");
  settle(&m);
  s = (Sum){0};
  for (int i = 0; i < 10; i++) {
    feed(&m, 5, BX, BY + 20000, BZ + 30000, AX, AY, AZ, &s);   // 위아래로 들썩이는 손
    feed(&m, 5, BX, BY - 20000, BZ + 30000, AX, AY, AZ, &s);
  }
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx < -300 && s.sy == 0, "가로만 움직임");

  printf("[가로·세로만: 안 멈추고 가로에서 세로로 꺾어도 세로 움직임을 거의 다 살림]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY, BZ + 30000, AX, AY, AZ, &s);      // 가로 0.5초
  feed(&m, 50, BX, BY + 30000, BZ, AX, AY, AZ, &s);      // 바로 세로 0.5초
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  int turn_x = s.sx, turn_y = s.sy;
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY + 30000, BZ, AX, AY, AZ, &s);      // 비교: 세로만 0.5초
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  꺾기: (%d, %d), 세로만: (0, %d)\n", turn_x, turn_y, s.sy);
  CHECK(turn_x < -200 && turn_y > s.sy * 8 / 10, "가로도 세로도 움직임");

  printf("[가로·세로만: 멈췄다가 다른 방향으로 움직이면 새로 판단]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY, BZ + 30000, AX, AY, AZ, &s);
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);              // 0.3초 멈춤
  int x1 = s.sx;
  feed(&m, 50, BX, BY - 30000, BZ, AX, AY, AZ, &s);
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx == x1 && s.sy < -200, "두 번째는 세로로만");

  printf("[가로·세로만: 느린 미세 조정(7도/초)도 움직임]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 100, BX, BY, BZ + 7000, AX, AY, AZ, &s);
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  (%d, %d)\n", s.sx, s.sy);
  CHECK(s.sx < -40 && s.sy == 0, "조금 움직임");

  printf("[가로·세로만: 클릭 자리 고정도 그대로]\n");
  settle(&m);
  s = (Sum){0};
  feed(&m, 50, BX, BY, BZ + 30000, AX, AY, AZ, &s);
  feed(&m, 30, BX, BY, BZ, AX, AY, AZ, &s);
  int cxp = s.sx, cyp = s.sy;
  feed(&m, 3, BX, BY + 60000, BZ + 20000, AX, AY - 2500, AZ, &s);   // 손목 튕기기
  feed(&m, 50, BX, BY, BZ, AX, AY, AZ, &s);
  printf("  튕기기 전 (%d, %d) → 클릭 뒤 (%d, %d), 클릭 %d\n", cxp, cyp, s.sx, s.sy, s.clicks);
  CHECK(s.clicks == 1 && s.sx == cxp && s.sy == cyp, "클릭 자리 = 튕기기 전 자리");

  printf("결과: %s (실패 %d)\n", fails ? "실패" : "통과", fails);
  return fails ? 2 : 0;
}
