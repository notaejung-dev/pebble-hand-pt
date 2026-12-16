// airmouse.c — 에어 마우스 계산 (자이로로 이동, 가속도로 클릭)
#include "airmouse.h"

// 속도 단계별 기본 배율: 1도 돌릴 때 커서 픽셀 수 (천천히 돌릴 때 기준)
// 3단계(기본)에서 천천히 10도 돌리면 약 250픽셀, 빠르게 휙 돌리면 더 멀리 감
static const int32_t SPEED_PX_PER_DEG[AM_SPEED_LEVELS] = { 10, 15, 22, 32, 45 };
// 빨리 돌릴수록 더 멀리: 이 각속도(도/초)마다 배율이 1배씩 늘어남
#define AM_ACCEL_DPS 60
// 클릭 감도 단계별 흔들림 기준 (mg). 0단계 = 세게 굽혀야 클릭, 3단계 = 살짝만 굽혀도 클릭
// (기록해 둔 평소 손짓 40개의 순간 흔들림이 583~1685 → 기본 1단계 1700 은 그보다 조금 위)
static const int CLICK_THR[AM_CLICK_LEVELS] = { 2400, 1700, 1200, 800 };

// 축 잇기 방법: {좌우에 쓰는 축, 위아래에 쓰는 축} (0 X, 1 Y, 2 Z)
static const uint8_t AXES[AM_AXIS_MODES][2] = { {2, 1}, {2, 0}, {1, 2}, {0, 2}, {1, 0}, {0, 1} };
static const char *AXIS_NAMES[AM_AXIS_MODES] = {
  "좌우 Z / 위아래 Y", "좌우 Z / 위아래 X", "좌우 Y / 위아래 Z",
  "좌우 X / 위아래 Z", "좌우 Y / 위아래 X", "좌우 X / 위아래 Y",
};

static int clamp_axis(int axis) {
  return (axis >= 0 && axis < AM_AXIS_MODES) ? axis : AM_AXIS_DEFAULT;
}

int airmouse_click_threshold(int level) {
  if (level < 0) level = 0;
  if (level >= AM_CLICK_LEVELS) level = AM_CLICK_LEVELS - 1;
  return CLICK_THR[level];
}

const char *airmouse_axis_name(int axis) { return AXIS_NAMES[clamp_axis(axis)]; }
int airmouse_axis_h(int axis) { return AXES[clamp_axis(axis)][0]; }
int airmouse_axis_v(int axis) { return AXES[clamp_axis(axis)][1]; }

// 늦춰 둔 이동량과 픽셀 나머지를 모두 버림
static void drop_motion(AirMouse *m) {
  for (int i = 0; i < AM_DELAY_TICKS; i++) { m->pend_dx[i] = 0; m->pend_dy[i] = 0; }
  m->frac_x = m->frac_y = 0;
}

void airmouse_reset(AirMouse *m) {
  int speed = m->speed, cl = m->click_level, axis = m->axis;
  for (int k = 0; k < 3; k++) {
    m->lp[k] = 0; m->bias[k] = 0; m->settle_sum[k] = 0;
    m->rate_sum[k] = 0; m->last_rate[k] = 0;
  }
  m->tick_sum[0] = m->tick_sum[1] = 0;
  m->n_acc = 0;
  m->n_gyro = 0;
  m->click_block_until = 0;
  m->peak = m->last_peak = 0;
  m->has_neutral = 0;
  m->paused = 0;
  m->speed = speed;
  m->click_level = cl;
  m->axis = clamp_axis(axis);
  m->freeze = 0;
  m->pending_click = 0;
  drop_motion(m);
}

void airmouse_toggle_pause(AirMouse *m) {
  m->paused = !m->paused;
  drop_motion(m);              // 멈출 때도, 다시 시작할 때도 남은 움직임은 버림
}

void airmouse_right_click(AirMouse *m) {
  m->pending_click = 2;
  drop_motion(m);              // 버튼 누를 때 흔들린 움직임 버림
  m->freeze = AM_FREEZE_TICKS;
}

// ── 클릭: 가속도 ───────────────────────────────────────
void airmouse_accel(AirMouse *m, int16_t x, int16_t y, int16_t z) {
  int32_t a[3] = { x, y, z };

  // 1) 천천히 따라가는 평균 (중력 방향, 약 0.08초 반응)
  if (m->n_acc == 0) {
    for (int k = 0; k < 3; k++) m->lp[k] = a[k] * 16;
  } else {
    for (int k = 0; k < 3; k++) m->lp[k] += (a[k] * 16 - m->lp[k]) / 8;
  }
  m->n_acc++;

  // 2) 순간 흔들림 = 지금 값 - 평균 (세 축 절댓값 합)
  int32_t hp = 0;
  for (int k = 0; k < 3; k++) {
    int32_t d = a[k] - m->lp[k] / 16;
    hp += d < 0 ? -d : d;
  }
  if (hp > m->peak) m->peak = (int)hp;

  // 3) 왼쪽 클릭: 흔들림이 기준을 넘고, 직전 클릭에서 0.3초 지났을 때 (처음 0.1초는 평균이 자리 잡는 중이라 건너뜀)
  if (m->has_neutral && !m->paused && m->n_acc > 10 && m->n_acc >= m->click_block_until &&
      hp > airmouse_click_threshold(m->click_level)) {
    m->pending_click = 1;
    m->click_block_until = m->n_acc + AM_CLICK_GAP;
  }
}

// ── 이동: 자이로 ───────────────────────────────────────
// 손떨림 구간을 뺀 각속도: 아주 느린 회전은 0, 그보다 빠르면 구간만큼 빼고 씀
static int32_t deadzone(int32_t r) {
  if (r > AM_DEADZONE) return r - AM_DEADZONE;
  if (r < -AM_DEADZONE) return r + AM_DEADZONE;
  return 0;
}

// 0.1초 회전량(1000분의 1도/초 × 샘플 수) → 커서 픽셀 ×16
static int32_t turn_to_px16(int32_t sum, int32_t px_per_deg) {
  // 회전 각도(1000분의 1도) = 합 ÷ 100 (샘플 간격 0.01초)
  int64_t mdeg = sum / 100;
  int64_t a = mdeg < 0 ? -mdeg : mdeg;
  // 평균 각속도(도/초) = 각도(1000분의 1도) ÷ 100 (0.1초 동안이므로)
  int64_t dps = a / 100;
  if (dps > 600) dps = 600;
  // 픽셀×16 = 각도 × 배율 × (1 + 각속도/AM_ACCEL_DPS) × 16 ÷ 1000
  int64_t v = a * px_per_deg * 16 * (AM_ACCEL_DPS + dps) / AM_ACCEL_DPS / 1000;
  if (v > 2000 * 16) v = 2000 * 16;
  return (int32_t)(mdeg < 0 ? -v : v);
}

int airmouse_gyro(AirMouse *m, int32_t gx, int32_t gy, int32_t gz, AirMouseOut *out) {
  int32_t g[3] = { gx, gy, gz };
  m->n_gyro++;

  // 1) 처음 0.3초: 가만히 있을 때 값을 모아 영점으로 씀
  if (!m->has_neutral) {
    for (int k = 0; k < 3; k++) m->settle_sum[k] += g[k];
    if (m->n_gyro >= AM_SETTLE) {
      for (int k = 0; k < 3; k++) m->bias[k] = m->settle_sum[k] * 16 / (int32_t)m->n_gyro;
      m->has_neutral = 1;
      m->tick_sum[0] = m->tick_sum[1] = 0;   // 영점 잡기 전 값은 이동에 쓰지 않음
    }
  }

  // 2) 영점을 뺀 각속도. 거의 안 움직일 때는 영점을 아주 천천히 따라가서 시간이 지나며 생기는 치우침을 지움
  int32_t r[3];
  for (int k = 0; k < 3; k++) {
    r[k] = g[k] - m->bias[k] / 16;
    if (m->has_neutral && r[k] > -AM_DEADZONE && r[k] < AM_DEADZONE) {
      m->bias[k] += (g[k] * 16 - m->bias[k]) / 256;
    }
    m->rate_sum[k] += r[k];
  }
  int h = airmouse_axis_h(m->axis), v = airmouse_axis_v(m->axis);
  m->tick_sum[0] += deadzone(r[h]);
  m->tick_sum[1] += deadzone(r[v]);

  if (m->n_gyro % AM_TICK != 0) return 0;

  // ── 0.1초마다 ──
  int32_t sum_h = m->tick_sum[0], sum_v = m->tick_sum[1];
  m->tick_sum[0] = m->tick_sum[1] = 0;
  for (int k = 0; k < 3; k++) { m->last_rate[k] = m->rate_sum[k] / AM_TICK; m->rate_sum[k] = 0; }
  m->last_peak = m->peak;
  m->peak = 0;
  out->dx = out->dy = 0;
  out->click = 0;

  if (!m->has_neutral || m->paused) {
    m->pending_click = 0;
    return 1;
  }

  // 회전량 → 커서 이동
  //   좌우: 축 방향으로 + 회전(위에서 볼 때 반시계)이면 커서 왼쪽 → 부호를 뒤집음
  //   위아래: + 회전이면 커서 아래
  //   (실제 방향이 반대면 폰 도우미의 '좌우 뒤집기'·'위아래 뒤집기'로 바꿈)
  int32_t px = SPEED_PX_PER_DEG[(m->speed >= 0 && m->speed < AM_SPEED_LEVELS) ? m->speed : AM_SPEED_DEFAULT];
  m->frac_x += -turn_to_px16(sum_h, px);
  m->frac_y += turn_to_px16(sum_v, px);
  int16_t cx = (int16_t)(m->frac_x / 16);    // 픽셀 (나머지는 다음 틱으로)
  int16_t cy = (int16_t)(m->frac_y / 16);
  m->frac_x -= (int32_t)cx * 16;
  m->frac_y -= (int32_t)cy * 16;

  if (m->pending_click) {
    // 클릭: 늦춰 둔 움직임과 이번 움직임을 버리고 잠깐 멈춤 → 커서가 제자리에서 클릭
    out->click = (uint8_t)m->pending_click;
    m->pending_click = 0;
    drop_motion(m);
    m->freeze = AM_FREEZE_TICKS;
    return 1;
  }
  if (m->freeze > 0) {
    m->freeze--;
    drop_motion(m);
    return 1;
  }
  // 가장 오래 늦춘 이동량을 내보내고, 이번 이동량을 줄 끝에 넣음
  out->dx = m->pend_dx[0];
  out->dy = m->pend_dy[0];
  for (int i = 0; i + 1 < AM_DELAY_TICKS; i++) {
    m->pend_dx[i] = m->pend_dx[i + 1];
    m->pend_dy[i] = m->pend_dy[i + 1];
  }
  m->pend_dx[AM_DELAY_TICKS - 1] = cx;
  m->pend_dy[AM_DELAY_TICKS - 1] = cy;
  return 1;
}
