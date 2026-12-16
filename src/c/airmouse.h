// airmouse.h — 에어 마우스 계산 (시계 기능과 분리된 순수 C 코드, PC에서도 시험 가능)
// 자이로 방식: 팔을 돌리는 속도(각속도)만큼 커서를 움직임 (손을 멈추면 커서도 멈춤)
//   - 자이로 값은 자이로 커스텀 펌웨어(taejung/v4.48.3-gyro)에서만 나옴
// 왼쪽 클릭: 손목을 순간적으로 굽힐 때 생기는 짧고 날카로운 흔들림 (가속도계로 잡음)
#pragma once
#include <stdint.h>

#define AM_TICK          10     // 자이로 100Hz 10샘플(0.1초)마다 이동량을 냄
#define AM_SETTLE        30     // 켜고 0.3초 동안 가만히 있는 값으로 자이로 영점(치우침)을 잡음
#define AM_DEADZONE      1500   // 이보다 느린 회전(1000분의 1도/초, 곧 1.5도/초)은 손떨림으로 보고 무시
#define AM_DELAY_TICKS   2      // 이동량을 0.2초 늦게 내보냄 (그사이 클릭이 잡히면 손목 굽힌 움직임은 버림)
#define AM_FREEZE_TICKS  3      // 클릭 뒤 0.3초 동안 커서를 멈춤 (손목이 돌아오는 움직임 무시)
#define AM_CLICK_GAP     30     // 클릭 뒤 0.3초(가속도 30샘플) 동안은 다음 클릭을 받지 않음
#define AM_SPEED_LEVELS  5
#define AM_CLICK_LEVELS  4
#define AM_AXIS_MODES    6      // 자이로 축을 커서 좌우·위아래에 잇는 방법 수
#define AM_CLICK_DEFAULT 1      // 기본 클릭 감도 단계 (1700mg)
#define AM_SPEED_DEFAULT 2      // 기본 속도 단계
#define AM_AXIS_DEFAULT  0      // 기본 축: 좌우 = Z축 회전, 위아래 = Y축 회전 (화면이 위를 볼 때 기준, 추측)

// 0.1초마다 나오는 결과
typedef struct {
  int16_t dx, dy;   // 커서 이동 (화면 픽셀 기준, 오른쪽·아래가 +)
  uint8_t click;    // 0 없음, 1 왼쪽 클릭, 2 오른쪽 클릭
} AirMouseOut;

typedef struct {
  // 클릭 (가속도)
  int32_t lp[3];        // 천천히 따라가는 가속도 평균 ×16
  uint32_t n_acc;       // 받은 가속도 샘플 수
  uint32_t click_block_until;  // 이 가속도 샘플 전까지 클릭 안 받음
  int peak;             // 이번 틱의 가장 큰 흔들림 (화면 표시·감도 맞추기용)
  int last_peak;        // 바로 전 틱의 흔들림
  // 이동 (자이로)
  uint32_t n_gyro;      // 받은 자이로 샘플 수
  int32_t bias[3];      // 자이로 영점 (가만히 있을 때 나오는 값) ×16
  int32_t settle_sum[3];       // 영점 잡는 동안의 합
  int32_t tick_sum[2];  // 이번 0.1초 동안 좌우·위아래 회전량 합 (1000분의 1도/초 × 샘플 수)
  int32_t rate_sum[3];  // 이번 0.1초 동안 각 축 각속도 합 (영점 뺀 값)
  int32_t last_rate[3]; // 바로 전 0.1초의 평균 각속도 (화면 표시용)
  int has_neutral;      // 영점을 잡았나
  int paused;           // 멈춤 상태 (가운데 버튼)
  int speed;            // 속도 단계 0~4
  int click_level;      // 클릭 감도 단계 0~3 (클수록 살짝만 굽혀도 클릭)
  int axis;             // 축 잇기 방법 0~5
  int freeze;           // 남은 멈춤 틱 수
  int pending_click;    // 생긴 클릭 (1 왼쪽, 2 오른쪽), 다음 틱에 내보냄
  int16_t pend_dx[AM_DELAY_TICKS], pend_dy[AM_DELAY_TICKS];  // 늦게 내보낼 이동량 (클릭이면 버림)
  int32_t frac_x, frac_y;      // 픽셀 아래 나머지 (×16, 아주 느린 이동도 쌓이게)
} AirMouse;

// 클릭 감도 단계별 흔들림 기준값 (mg)
int airmouse_click_threshold(int level);

// 축 잇기 방법의 이름 (예: "좌우 Z / 위아래 Y")
const char *airmouse_axis_name(int axis);
// 축 잇기 방법이 쓰는 축 번호 (0 X, 1 Y, 2 Z)
int airmouse_axis_h(int axis);
int airmouse_axis_v(int axis);

// 초기화 (속도·감도·축 설정은 유지). 다시 0.3초 동안 영점을 잡음
void airmouse_reset(AirMouse *m);

// 가속도 한 샘플 넣기 (mg): 손목 굽히기 클릭만 봄
void airmouse_accel(AirMouse *m, int16_t x, int16_t y, int16_t z);

// 자이로 한 샘플 넣기 (1000분의 1도/초, 100Hz). AM_TICK 샘플마다 1을 돌려주고 out 에 0.1초 결과를 채움
int airmouse_gyro(AirMouse *m, int32_t gx, int32_t gy, int32_t gz, AirMouseOut *out);

// 멈춤/다시 시작
void airmouse_toggle_pause(AirMouse *m);

// 오른쪽 클릭 (버튼): 누를 때 흔들림을 버리고 잠깐 멈춤
void airmouse_right_click(AirMouse *m);
