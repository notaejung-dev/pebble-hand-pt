// airmouse.h — 에어 마우스 계산 (시계 기능과 분리된 순수 C 코드, PC에서도 시험 가능)
// 기울기 조이스틱 방식: 기준 자세에서 팔뚝이 기울어진 만큼 커서 속도를 냄 (자이로는 SDK에 없어서 가속도만 씀)
// 왼쪽 클릭: 손목을 순간적으로 굽힐 때 생기는 짧고 날카로운 흔들림
#pragma once
#include <stdint.h>

#define AM_TICK         10     // 0.1초(100Hz 10샘플)마다 이동량을 냄
#define AM_SETTLE       30     // 켜고 0.3초 뒤 그 자세를 기준으로 잡음
#define AM_DEADZONE     60     // 기준 자세에서 이만큼(mg, 약 3.5도)까지는 멈춤
#define AM_FREEZE_TICKS 3      // 클릭 뒤 0.3초 동안 커서를 멈춤 (손목이 돌아오는 움직임 무시)
#define AM_CLICK_GAP    30     // 클릭 뒤 0.3초 동안은 다음 클릭을 받지 않음
#define AM_SPEED_LEVELS 5
#define AM_CLICK_LEVELS 4
#define AM_CLICK_DEFAULT 1     // 기본 클릭 감도 단계 (1700mg)
#define AM_SPEED_DEFAULT 2     // 기본 속도 단계

// 0.1초마다 나오는 결과
typedef struct {
  int16_t dx, dy;   // 커서 이동 (화면 픽셀 기준, 오른쪽·아래가 +)
  uint8_t click;    // 0 없음, 1 왼쪽 클릭, 2 오른쪽 클릭
} AirMouseOut;

typedef struct {
  int32_t lp[3];        // 천천히 따라가는 평균(중력 방향) ×16
  int32_t neutral[3];   // 기준 자세 (mg)
  uint32_t n;           // 받은 샘플 수
  int has_neutral;      // 기준 자세를 잡았나
  int paused;           // 멈춤 상태 (가운데 버튼)
  int speed;            // 속도 단계 0~4
  int click_level;      // 클릭 감도 단계 0~3 (클수록 살짝만 굽혀도 클릭)
  uint32_t click_block_until;  // 이 샘플 전까지 클릭 안 받음
  int freeze;           // 남은 멈춤 틱 수
  int pending_click;    // 이번 틱에 생긴 클릭 (1 왼쪽, 2 오른쪽)
  int16_t pend_dx, pend_dy;    // 0.1초 늦게 내보낼 이동량 (클릭이면 버림)
  int32_t frac_x, frac_y;      // 픽셀 아래 나머지 (×16, 아주 느린 이동도 쌓이게)
  int peak;             // 이번 틱의 가장 큰 흔들림 (화면 표시·감도 맞추기용)
  int last_peak;        // 바로 전 틱의 흔들림
} AirMouse;

// 클릭 감도 단계별 흔들림 기준값 (mg)
int airmouse_click_threshold(int level);

// 초기화 (속도·감도 단계는 유지)
void airmouse_reset(AirMouse *m);

// 가속도 한 샘플 넣기. AM_TICK 샘플마다 1을 돌려주고 out 에 0.1초 결과를 채움
int airmouse_sample(AirMouse *m, int16_t x, int16_t y, int16_t z, AirMouseOut *out);

// 멈춤/다시 시작 (다시 시작하면 지금 자세가 새 기준)
void airmouse_toggle_pause(AirMouse *m);

// 오른쪽 클릭 (버튼): 누를 때 흔들림을 버리고 잠깐 멈춤
void airmouse_right_click(AirMouse *m);
