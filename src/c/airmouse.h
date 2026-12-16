// airmouse.h — 에어 마우스 계산 (시계 기능과 분리된 순수 C 코드, PC에서도 시험 가능)
// 자이로 방식: 팔을 돌리는 속도(각속도)만큼 커서를 움직임 (손을 멈추면 커서도 멈춤)
//   기본은 자동 축: 가속도로 잰 중력 방향을 기준으로 화면 좌우·위아래를 정해서 손목 각도와 상관없이 같은 손짓이 같은 방향
//   - 자이로 값은 자이로 커스텀 펌웨어(taejung/v4.48.3-gyro)에서만 나옴
// 왼쪽 클릭: 손목을 순간적으로 굽힐 때 생기는 짧고 날카로운 흔들림 (가속도계로 잡음)
#pragma once
#include <stdint.h>

#define AM_TICK          10     // 자이로 100Hz 10샘플(0.1초)마다 이동량을 냄
#define AM_STILL_WIN     50     // 0.5초(50샘플) 동안 자이로 값이 거의 안 변하면 "가만히 있음"으로 보고 그 평균을 영점으로 씀
#define AM_STILL_RANGE   4000   // 가만히 있음으로 볼 흔들림 폭 (세 축 각각 최대-최소, 1000분의 1도/초 → 4도/초, 팔을 내밀고 있을 때의 떨림 정도)
#define AM_STILL_JUMP    5000   // 영점이 잡힌 뒤에는 기존 영점에서 5도/초 안쪽일 때만 새 영점으로 바꿈 (아주 느린 회전을 영점으로 오해하지 않게)
#define AM_SETTLE_MAX    200    // 켜고 2초 안에 가만히 있는 구간이 없으면 그때까지 평균으로 영점을 잡음
#define AM_DEADZONE      1500   // 이보다 느린 회전(1.5도/초)일 때만 영점을 천천히 따라감
#define AM_TIGHTEN       5000   // 손떨림 줄이기 기준: 초당 5°(GyroWiki 2D 예시값) 아래는 빠르기에 비례해 줄임
#define AM_SMOOTH_TICKS  3      // 작은 움직임만 부드럽게: 최근 0.3초 평균을 씀
#define AM_SMOOTH_LO     5000   //   초당 5° 아래면 전부 평균으로,
#define AM_SMOOTH_HI     10000  //   초당 10° 넘으면 그대로(평균 안 함), 그 사이는 섞음 (큰 움직임은 늦어지지 않음)
#define AM_DELAY_TICKS   1      // 이동량을 0.1초 늦게 내보냄 (그사이 클릭이 잡히면 손목 굽힌 움직임은 버림)
#define AM_REWIND_TICKS  3      // 클릭이 잡히면 직전 0.3초 동안 내보낸 이동을 되돌려, 손목을 튕기기 전 자리에서 클릭
#define AM_FREEZE_TICKS  3      // 클릭 뒤 0.3초 동안 커서를 멈춤 (손목이 돌아오는 움직임 무시)
#define AM_CLICK_GAP     30     // 클릭 뒤 0.3초(가속도 30샘플) 동안은 다음 클릭을 받지 않음
#define AM_SPEED_LEVELS  5
#define AM_CLICK_LEVELS  4
#define AM_AXIS_MODES    7      // 축 잇기 방법 수: 0 = 자동(중력 기준), 1~6 = 시계 축 고정
#define AM_CLICK_DEFAULT 1      // 기본 클릭 감도 단계 (1700mg)
#define AM_SPEED_DEFAULT 2      // 기본 속도 단계
#define AM_AXIS_DEFAULT  0      // 기본: 자동(중력 기준). 손목을 어떻게 돌려 차고 있어도 화면 기준 좌우·위아래로 바꿈
#define AM_GRAV_BLEND    50     // 중력 방향에 가속도를 섞는 비율 1/50 = 2% (상보 필터, 자이로 98%)
#define AM_GRAV_MIN      300    // 중력 방향 계산에 쓸 최소 크기(mg). 이보다 작으면 직전 방향을 그대로 씀
#define AM_ACCEL_DEFAULT 0      // 기본: 가속 없음 (돌린 각도에 비례해서만 움직임). 1이면 빨리 돌릴수록 더 멀리 감
#define AM_LOCK_MIN      50000  // 가로·세로 판단: 0.1초에 0.5도(회전량 합 50000) 넘게 돌면 바로 방향을 정함
#define AM_LOCK_TICKS    2      // 그보다 작게 움직이면 0.2초 동안 모아 보고 큰 쪽으로 정함
#define AM_LOCK_RATIO    15     // 한쪽이 다른 쪽의 1.5배(15/10) 넘으면 그쪽으로 바로 정함
#define AM_SWITCH_RATIO  25     // 움직이는 중 방향 바꾸기: 다른 쪽이 지금 쪽의 2.5배 넘게
#define AM_SWITCH_TICKS  2      //   0.2초 이어지면 바꿈 (그동안의 움직임도 살림)
#define AM_LOCK_IDLE     2      // 0.2초 동안 안 움직이면 방향 잠금을 풀고 다음 움직임에서 다시 판단

// 0.1초마다 나오는 결과
typedef struct {
  int16_t dx, dy;   // 커서 이동 (화면 픽셀 기준, 오른쪽·아래가 +)
  uint8_t click;    // 0 없음, 1 왼쪽 클릭, 2 오른쪽 클릭
} AirMouseOut;

typedef struct {
  // 클릭 (가속도)
  int32_t lp[3];        // 천천히 따라가는 가속도 평균 ×16
  int32_t grav[3];      // 중력 방향 (가속도를 더 천천히 따라간 평균) ×16, 자동 축 모드에서 씀
  uint32_t n_acc;       // 받은 가속도 샘플 수
  uint32_t click_block_until;  // 이 가속도 샘플 전까지 클릭 안 받음
  int peak;             // 이번 틱의 가장 큰 흔들림 (화면 표시·감도 맞추기용)
  int last_peak;        // 바로 전 틱의 흔들림
  // 이동 (자이로)
  uint32_t n_gyro;      // 받은 자이로 샘플 수
  int32_t bias[3];      // 자이로 영점 (가만히 있을 때 나오는 값) ×16
  int32_t settle_sum[3];       // 영점 잡는 동안의 합
  uint32_t still_n;     // 가만히 있음 확인 구간에 모은 샘플 수
  int32_t still_sum[3], still_min[3], still_max[3];  // 그 구간의 합·최소·최대 (영점 다시 잡기용)
  uint32_t rezero_count;       // 가만히 있을 때 영점을 다시 잡은 횟수 (화면 표시용)
  int32_t tick_sum[2];  // 이번 0.1초 동안 좌우·위아래 회전량 합 (1000분의 1도/초 × 샘플 수)
  int32_t rate_sum[3];  // 이번 0.1초 동안 각 축 각속도 합 (영점 뺀 값)
  int32_t last_rate[3]; // 바로 전 0.1초의 평균 각속도 (화면 표시용)
  int32_t pitch_dir[2]; // 자동 모드의 위아래 회전축 (시계 Y·Z 성분, 1000 = 1). 팔이 수직일 때 직전 값을 씀
  int has_neutral;      // 영점을 잡았나
  int paused;           // 멈춤 상태 (가운데 버튼)
  int speed;            // 속도 단계 0~4
  int click_level;      // 클릭 감도 단계 0~3 (클수록 살짝만 굽혀도 클릭)
  int axis;             // 축 잇기 방법 0~6
  int accel;            // 1 = 빨리 돌릴수록 더 멀리(가속), 0 = 돌린 각도에 비례(가속 없음)
  int straight;         // 1 = 가로·세로로만 움직임 (대각선 없음)
  int lock;             // 지금 움직이는 방향: 0 아직 안 정함, 1 가로, 2 세로
  int lock_idle;        // 안 움직인 틱 수 (잠금 풀기용)
  int lock_sw;          // 다른 방향이 크게 이어진 틱 수 (방향 바꾸기용)
  int und_n;            // 방향을 못 정한 채 모은 틱 수
  int32_t und_h, und_v; // 방향을 정하기 전에 모은 회전량 (정하면 그쪽 것을 한꺼번에 내보냄)
  int32_t sw_acc;       // 방향 바꾸기를 기다리는 동안 모은 다른 쪽 회전량
  int32_t sm_h[AM_SMOOTH_TICKS], sm_v[AM_SMOOTH_TICKS];  // 부드럽게 할 몫을 최근 0.3초 모아 둔 것
  int sm_i;             // 그 고리에서 다음에 쓸 자리
  int freeze;           // 남은 멈춤 틱 수
  int pending_click;    // 생긴 클릭 (1 왼쪽, 2 오른쪽), 다음 틱에 내보냄
  int16_t pend_dx[AM_DELAY_TICKS], pend_dy[AM_DELAY_TICKS];
  int16_t hist_dx[AM_REWIND_TICKS], hist_dy[AM_REWIND_TICKS];  // 최근에 내보낸 이동량 (클릭 때 되돌리기용)  // 늦게 내보낼 이동량 (클릭이면 버림)
  int32_t frac_x, frac_y;      // 픽셀 아래 나머지 (×16, 아주 느린 이동도 쌓이게)
} AirMouse;

// 클릭 감도 단계별 흔들림 기준값 (mg)
int airmouse_click_threshold(int level);

// 축 잇기 방법의 이름 (예: "자동(중력 기준)", "좌우 Z / 위아래 Y")
const char *airmouse_axis_name(int axis);
// 축 잇기 방법이 쓰는 축 번호 (0 X, 1 Y, 2 Z). 자동 모드(0)에서는 -1
int airmouse_axis_h(int axis);
int airmouse_axis_v(int axis);

// 각속도(영점 뺀 X·Y·Z, 1000분의 1도/초)를 커서 좌우·위아래 회전 속도로 바꿈 (+ = 오른쪽·아래)
void airmouse_project(AirMouse *m, const int32_t r[3], int32_t *rate_h, int32_t *rate_v);

// 0.1초 회전량(좌우·위아래)을 가로나 세로 한쪽으로만 남김 (straight 가 1일 때 airmouse_gyro 안에서 씀)
void airmouse_straighten(AirMouse *m, int32_t *sum_h, int32_t *sum_v);

// 초기화 (속도·감도·축 설정은 유지). 다시 가만히 있는 0.5초로 영점을 잡음
void airmouse_reset(AirMouse *m);

// 가속도 한 샘플 넣기 (mg): 손목 굽히기 클릭만 봄
void airmouse_accel(AirMouse *m, int16_t x, int16_t y, int16_t z);

// 자이로 한 샘플 넣기 (1000분의 1도/초, 100Hz). AM_TICK 샘플마다 1을 돌려주고 out 에 0.1초 결과를 채움
int airmouse_gyro(AirMouse *m, int32_t gx, int32_t gy, int32_t gz, AirMouseOut *out);

// 멈춤/다시 시작
void airmouse_toggle_pause(AirMouse *m);

// 영점 다시 잡기 (버튼): 지금부터 가만히 있는 0.5초로 새 영점을 잡음. 설정은 유지
void airmouse_rezero(AirMouse *m);

// 오른쪽 클릭 (버튼): 누를 때 흔들림을 버리고 잠깐 멈춤
void airmouse_right_click(AirMouse *m);
