// airmouse.c — 에어 마우스 계산 (자이로로 이동, 가속도로 클릭)
#include "airmouse.h"

// 속도 단계별 기본 배율: 1도 돌릴 때 커서 픽셀 수 (천천히 돌릴 때 기준)
// 3단계(기본)에서 천천히 10도 돌리면 약 230픽셀, 빠르게 휙 돌리면 조금 더 멀리 감
// 속도 단계별 픽셀/도 (GyroWiki 권장: 화면 폭을 팔 45°~22.5°로 가로지름. 화면 폭 1920픽셀로 가정)
//   1단계 80° · 2단계 60° · 3단계(기본) 45° · 4단계 30° · 5단계 22.5° 에 화면 폭
static const int32_t SPEED_PX_PER_DEG[AM_SPEED_LEVELS] = { 24, 32, 43, 64, 85 };
// 빨리 돌릴수록 더 멀리: 이 각속도(도/초)마다 배율이 1배씩 늘어남
// 가속(켰을 때): GyroWiki 권장대로 천천히는 1배, 초당 75° 이상이면 2배, 그 사이는 비례 (2배에서 멈춤)
#define AM_ACCEL_DPS 75
// 클릭 감도 단계별 흔들림 기준 (mg). 0단계 = 세게 굽혀야 클릭, 3단계 = 살짝만 굽혀도 클릭
// (기록해 둔 평소 손짓 40개의 순간 흔들림이 583~1685 → 기본 1단계 1700 은 그보다 조금 위)
static const int CLICK_THR[AM_CLICK_LEVELS] = { 2400, 1700, 1200, 800 };

// 축 잇기 방법: {좌우에 쓰는 축, 위아래에 쓰는 축} (0 X, 1 Y, 2 Z, -1 = 자동)
static const int8_t AXES[AM_AXIS_MODES][2] = { {-1, -1}, {2, 1}, {2, 0}, {1, 2}, {0, 2}, {1, 0}, {0, 1} };
static const char *AXIS_NAMES[AM_AXIS_MODES] = {
  "자동(중력 기준)",
  "좌우 Z / 위아래 Y", "좌우 Z / 위아래 X", "좌우 Y / 위아래 Z",
  "좌우 X / 위아래 Z", "좌우 Y / 위아래 X", "좌우 X / 위아래 Y",
};

// 정수 제곱근 (math 라이브러리 없이 벡터 길이 계산)
static uint32_t isqrt64(uint64_t v) {
  uint64_t r = 0, bit = (uint64_t)1 << 62;
  while (bit > v) bit >>= 2;
  while (bit) {
    if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else { r >>= 1; }
    bit >>= 2;
  }
  return (uint32_t)r;
}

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

// 가로·세로 방향 잠금을 풀고 모아 둔 회전량을 버림
static void clear_lock(AirMouse *m) {
  m->lock = 0;
  m->lock_idle = 0;
  m->lock_sw = 0;
  m->und_n = 0;
  m->und_h = m->und_v = 0;
  m->sw_acc = 0;
}

// 늦춰 둔 이동량과 픽셀 나머지를 모두 버림 (부드럽게 하려고 모아 둔 몫도)
static void drop_motion(AirMouse *m) {
  for (int i = 0; i < AM_DELAY_TICKS; i++) { m->pend_dx[i] = 0; m->pend_dy[i] = 0; }
  for (int i = 0; i < AM_SMOOTH_TICKS; i++) { m->sm_h[i] = 0; m->sm_v[i] = 0; }
  m->sm_i = 0;
  m->frac_x = m->frac_y = 0;
  clear_lock(m);
}

// 최근에 내보낸 이동 기록을 지움 (멈춤·영점·클릭 뒤에는 되돌릴 것이 없음)
static void clear_hist(AirMouse *m) {
  for (int i = 0; i < AM_REWIND_TICKS; i++) { m->hist_dx[i] = 0; m->hist_dy[i] = 0; }
}

// 내보낸 이동량을 기록 (오래된 것부터 밀려남)
static void push_hist(AirMouse *m, int16_t dx, int16_t dy) {
  for (int i = 0; i + 1 < AM_REWIND_TICKS; i++) { m->hist_dx[i] = m->hist_dx[i + 1]; m->hist_dy[i] = m->hist_dy[i + 1]; }
  m->hist_dx[AM_REWIND_TICKS - 1] = dx;
  m->hist_dy[AM_REWIND_TICKS - 1] = dy;
}

void airmouse_reset(AirMouse *m) {
  int speed = m->speed, cl = m->click_level, axis = m->axis, accel = m->accel, straight = m->straight;
  for (int k = 0; k < 3; k++) {
    m->lp[k] = 0; m->grav[k] = 0; m->bias[k] = 0; m->settle_sum[k] = 0;
    m->rate_sum[k] = 0; m->last_rate[k] = 0;
  }
  m->tick_sum[0] = m->tick_sum[1] = 0;
  m->still_n = 0;
  m->rezero_count = 0;
  m->pitch_dir[0] = 1000; m->pitch_dir[1] = 0;   // 처음엔 화면이 위를 볼 때 값(위아래 = Y축 회전)
  m->n_acc = 0;
  m->n_gyro = 0;
  m->click_block_until = 0;
  m->peak = m->last_peak = 0;
  m->has_neutral = 0;
  m->paused = 0;
  m->speed = speed;
  m->click_level = cl;
  m->axis = clamp_axis(axis);
  m->accel = accel;
  m->straight = straight;
  m->freeze = 0;
  m->pending_click = 0;
  drop_motion(m);
  clear_hist(m);
}

void airmouse_rezero(AirMouse *m) {
  for (int k = 0; k < 3; k++) { m->settle_sum[k] = 0; }
  m->n_gyro = 0;
  m->still_n = 0;
  m->has_neutral = 0;          // 새 영점을 잡을 때까지 커서는 안 움직임
  m->pending_click = 0;
  drop_motion(m);
  clear_hist(m);
}

void airmouse_toggle_pause(AirMouse *m) {
  m->paused = !m->paused;
  drop_motion(m);              // 멈출 때도, 다시 시작할 때도 남은 움직임은 버림
  clear_hist(m);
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
    for (int k = 0; k < 3; k++) { m->lp[k] = a[k] * 16; m->grav[k] = a[k] * 16; }
  } else {
    for (int k = 0; k < 3; k++) {
      m->lp[k] += (a[k] * 16 - m->lp[k]) / 8;
      // 중력 방향(상보 필터): 자이로로 돌려 둔 값에 가속도를 2%씩만 섞음 (자이로 98%)
      //   팔을 휘두를 때 생기는 가속이 중력으로 잘못 섞여 축이 비틀어지는 것을 줄임
      m->grav[k] += (a[k] * 16 - m->grav[k]) / AM_GRAV_BLEND;
    }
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
// 손떨림 줄이기 (GyroWiki의 tightening): 좌우·위아래 합친 빠르기가 초당 5° 아래면
//   빠르기에 비례해 줄임 (2.5°/초 → 절반, 1°/초 → 5분의 1). 잘라 내지 않아서 느린 조정도 살아 있음
static void tighten(int32_t *h, int32_t *v) {
  uint32_t mag = isqrt64((uint64_t)((int64_t)*h * *h + (int64_t)*v * *v));
  if (mag >= AM_TIGHTEN) return;
  *h = (int32_t)((int64_t)*h * mag / AM_TIGHTEN);
  *v = (int32_t)((int64_t)*v * mag / AM_TIGHTEN);
}

// 0.1초 회전량(1000분의 1도/초 × 샘플 수) → 커서 픽셀 ×16
//   accel 이 0이면 돌린 각도에 정비례 (빠르기와 상관없이 1도 = 같은 픽셀)
static int32_t turn_to_px16(int32_t sum, int32_t px_per_deg, int accel) {
  // 회전 각도(1000분의 1도) = 합 ÷ 100 (샘플 간격 0.01초)
  int64_t mdeg = sum / 100;
  int64_t a = mdeg < 0 ? -mdeg : mdeg;
  // 평균 각속도(도/초) = 각도(1000분의 1도) ÷ 100 (0.1초 동안이므로)
  int64_t dps = a / 100;
  if (dps > AM_ACCEL_DPS) dps = AM_ACCEL_DPS;
  // 픽셀×16 = 각도 × 배율 × (1 + 각속도/AM_ACCEL_DPS) × 16 ÷ 1000
  int64_t v = accel ? a * px_per_deg * 16 * (AM_ACCEL_DPS + dps) / AM_ACCEL_DPS / 1000
                    : a * px_per_deg * 16 / 1000;
  if (v > 2000 * 16) v = 2000 * 16;
  return (int32_t)(mdeg < 0 ? -v : v);
}

// 각속도(시계 기준 X·Y·Z)를 커서 좌우·위아래 회전 속도로 바꿈
//   자동 모드: 가속도로 잰 중력(아래) 방향을 기준으로
//     좌우 = 중력 축을 도는 회전 (위에서 볼 때 시계 방향 = 오른쪽)
//     위아래 = 팔뚝(시계 X축, 9시→3시)을 아래로 숙이는 회전 (= 커서 아래)
//   → 손목을 엎든 세우든 같은 손짓이 같은 커서 방향이 됨. 팔뚝을 도는 비틀기는 커서에 안 씀
//   (시계를 오른손에 차면 위아래가 거꾸로 나오므로 폰 도우미의 '위아래 뒤집기'를 씀)
void airmouse_project(AirMouse *m, const int32_t r[3], int32_t *rate_h, int32_t *rate_v) {
  int h = airmouse_axis_h(m->axis), v = airmouse_axis_v(m->axis);
  if (h >= 0) {                      // 고정 모드: 좌우 = 그 축 회전의 반대 부호, 위아래 = 그 축 회전
    *rate_h = -r[h];
    *rate_v = r[v];
    return;
  }
  int64_t gx = m->grav[0] / 16, gy = m->grav[1] / 16, gz = m->grav[2] / 16;
  if (m->n_acc == 0) { gx = 0; gy = 0; gz = -1000; }   // 가속도가 아직 없으면 화면이 위를 본다고 봄
  uint32_t glen = isqrt64((uint64_t)(gx * gx + gy * gy + gz * gz));
  if (glen < AM_GRAV_MIN) { gx = 0; gy = 0; gz = -1000; glen = 1000; }
  // 좌우: 각속도를 중력(아래) 방향에 내린 값
  *rate_h = (int32_t)((r[0] * gx + r[1] * gy + r[2] * gz) / (int64_t)glen);
  // 위아래: 회전축 = 팔뚝(X) × 아래 = (0, -gz, gy). 팔이 거의 수직이면 직전 축을 씀
  uint32_t clen = isqrt64((uint64_t)(gy * gy + gz * gz));
  if (clen >= AM_GRAV_MIN) {
    m->pitch_dir[0] = (int32_t)(-gz * 1000 / (int64_t)clen);
    m->pitch_dir[1] = (int32_t)(gy * 1000 / (int64_t)clen);
  }
  *rate_v = (int32_t)(((int64_t)r[1] * m->pitch_dir[0] + (int64_t)r[2] * m->pitch_dir[1]) / 1000);
}

static int32_t iabs32(int32_t v) { return v < 0 ? -v : v; }

// 가로·세로로만 움직이기
//   - 움직이기 시작할 때: 0.1초에 0.5도 넘게 돌았고 한쪽이 1.5배 넘게 크면 바로 그쪽으로 정함.
//     애매하면 0.2초까지 모아 보고 큰 쪽으로 정함. 정하기 전에 모은 움직임은 정한 쪽으로 한꺼번에 내보냄
//   - 움직이는 동안: 정한 방향을 유지. 다른 쪽이 2.5배 넘게 0.2초 이어지면 그쪽으로 바꾸고 그동안의 움직임도 살림
//   - 0.2초 동안 안 움직이면(손떨림 구간 안) 잠금을 풀고 다음 움직임에서 다시 판단
void airmouse_straighten(AirMouse *m, int32_t *sum_h, int32_t *sum_v) {
  int32_t h = *sum_h, v = *sum_v;
  *sum_h = *sum_v = 0;
  if (h == 0 && v == 0) {
    if (++m->lock_idle >= AM_LOCK_IDLE) clear_lock(m);
    return;
  }
  m->lock_idle = 0;
  if (m->lock == 0) {
    m->und_h += h;
    m->und_v += v;
    m->und_n++;
    int32_t ah = iabs32(m->und_h), av = iabs32(m->und_v);
    int32_t big = ah > av ? ah : av, small = ah > av ? av : ah;
    int clear_win = big >= AM_LOCK_MIN && (int64_t)big * 10 >= (int64_t)small * AM_LOCK_RATIO;
    if (clear_win || m->und_n >= AM_LOCK_TICKS) {
      m->lock = ah >= av ? 1 : 2;
      if (m->lock == 1) *sum_h = m->und_h; else *sum_v = m->und_v;
      m->und_h = m->und_v = 0;
      m->und_n = 0;
    }
    return;
  }
  int32_t keep = m->lock == 1 ? h : v, other = m->lock == 1 ? v : h;
  if (iabs32(other) >= AM_LOCK_MIN && (int64_t)iabs32(other) * 10 >= (int64_t)iabs32(keep) * AM_SWITCH_RATIO) {
    m->lock_sw++;
    m->sw_acc += other;
  } else {
    m->lock_sw = 0;
    m->sw_acc = 0;
  }
  if (m->lock_sw >= AM_SWITCH_TICKS) {   // 방향 바꿈: 기다리는 동안 모은 다른 쪽 움직임을 내보냄
    m->lock = m->lock == 1 ? 2 : 1;
    if (m->lock == 1) *sum_h = m->sw_acc; else *sum_v = m->sw_acc;
    m->lock_sw = 0;
    m->sw_acc = 0;
    return;
  }
  if (m->lock == 1) *sum_h = h; else *sum_v = v;
}

// 작은 움직임만 부드럽게 (GyroWiki의 tiered smoothing)
//   0.1초 평균 빠르기가 초당 5° 아래면 이번 움직임을 최근 0.3초 평균으로 바꾸고, 10° 넘으면 그대로 둠.
//   그 사이는 빠를수록 그대로 쓰는 몫이 커짐. 평균으로 돌린 몫도 0.3초에 걸쳐 다 나가서 움직인 거리는 그대로
static void smooth_tick(AirMouse *m, int32_t *sum_h, int32_t *sum_v) {
  int64_t ah = *sum_h / AM_TICK, av = *sum_v / AM_TICK;        // 0.1초 평균 각속도(1000분의 1도/초)
  int32_t mag = (int32_t)isqrt64((uint64_t)(ah * ah + av * av));
  int32_t w = 1000;                                             // 그대로 쓰는 몫 (1000 = 전부)
  if (mag <= AM_SMOOTH_LO) w = 0;
  else if (mag < AM_SMOOTH_HI) w = (mag - AM_SMOOTH_LO) * 1000 / (AM_SMOOTH_HI - AM_SMOOTH_LO);
  int32_t dh = (int32_t)((int64_t)*sum_h * w / 1000), dv = (int32_t)((int64_t)*sum_v * w / 1000);
  m->sm_h[m->sm_i] = *sum_h - dh;
  m->sm_v[m->sm_i] = *sum_v - dv;
  m->sm_i = (m->sm_i + 1) % AM_SMOOTH_TICKS;
  int32_t th = 0, tv = 0;
  for (int i = 0; i < AM_SMOOTH_TICKS; i++) { th += m->sm_h[i]; tv += m->sm_v[i]; }
  *sum_h = dh + th / AM_SMOOTH_TICKS;
  *sum_v = dv + tv / AM_SMOOTH_TICKS;
}

int airmouse_gyro(AirMouse *m, int32_t gx, int32_t gy, int32_t gz, AirMouseOut *out) {
  int32_t g[3] = { gx, gy, gz };
  m->n_gyro++;

  // 1) 영점 잡기: 0.5초 동안 세 축 값이 거의 안 변하면(가만히 들고 있으면) 그 평균이 영점
  //    - 켤 때뿐 아니라 쓰는 동안에도 가만히 있을 때마다 다시 잡아서, 자이로 영점이 틀어져 커서가 흐르는 것을 막음
  //    - 켤 때 팔을 드는 중이었어도, 팔을 멈춘 뒤의 값으로 영점을 잡음
  for (int k = 0; k < 3; k++) {
    if (m->still_n == 0 || g[k] < m->still_min[k]) m->still_min[k] = g[k];
    if (m->still_n == 0 || g[k] > m->still_max[k]) m->still_max[k] = g[k];
    m->still_sum[k] = (m->still_n == 0 ? 0 : m->still_sum[k]) + g[k];
  }
  m->still_n++;
  int still_steady = 1;
  for (int k = 0; k < 3; k++) {
    if (m->still_max[k] - m->still_min[k] > AM_STILL_RANGE) still_steady = 0;
  }
  if (!still_steady) {
    m->still_n = 0;                          // 움직였음: 처음부터 다시 셈
  } else if (m->still_n >= AM_STILL_WIN) {
    int ok = 1;
    if (m->has_neutral) {                    // 이미 영점이 있으면 크게 다른 값은 느린 회전일 수 있어 안 씀
      for (int k = 0; k < 3; k++) {
        int32_t d = m->still_sum[k] / (int32_t)m->still_n - m->bias[k] / 16;
        if (d > AM_STILL_JUMP || d < -AM_STILL_JUMP) ok = 0;
      }
    }
    if (ok) {
      for (int k = 0; k < 3; k++) m->bias[k] = m->still_sum[k] * 16 / (int32_t)m->still_n;
      if (m->has_neutral) {
        m->rezero_count++;
        // 가만히 있던 동안 옛 영점으로 잰 이동량(흐름)은 모두 버림
        //   (늦춰 둔 몫·부드럽게 하려고 모아 둔 몫이 다시 잡은 뒤에 조금씩 흘러나가지 않게)
        drop_motion(m);
        m->tick_sum[0] = m->tick_sum[1] = 0;
      } else {
        m->has_neutral = 1;
        m->tick_sum[0] = m->tick_sum[1] = 0;   // 영점 잡기 전 값은 이동에 쓰지 않음
      }
    }
    m->still_n = 0;
  }
  if (!m->has_neutral) {
    for (int k = 0; k < 3; k++) m->settle_sum[k] += g[k];
    if (m->n_gyro >= AM_SETTLE_MAX) {          // 2초 동안 가만히 있는 구간이 없었으면 평균으로라도 시작
      for (int k = 0; k < 3; k++) m->bias[k] = m->settle_sum[k] * 16 / (int32_t)m->n_gyro;
      m->has_neutral = 1;
      m->tick_sum[0] = m->tick_sum[1] = 0;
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
  // 3) 상보 필터의 자이로 쪽: 시계가 돈 만큼 중력 방향도 시계 기준으로 반대로 돌림 (dg = -(ω × g)·dt)
  //    ω는 1000분의 1도/초, dt = 0.01초 → 라디안 계수 0.01 × π/180 / 1000 ≈ 17453 / 10^11
  if (m->has_neutral && m->n_acc > 0) {
    int64_t gx = m->grav[0], gy = m->grav[1], gz = m->grav[2];
    int64_t cx = (int64_t)r[1] * gz - (int64_t)r[2] * gy;
    int64_t cy = (int64_t)r[2] * gx - (int64_t)r[0] * gz;
    int64_t cz = (int64_t)r[0] * gy - (int64_t)r[1] * gx;
    m->grav[0] -= (int32_t)(cx * 17453 / 100000000000LL);
    m->grav[1] -= (int32_t)(cy * 17453 / 100000000000LL);
    m->grav[2] -= (int32_t)(cz * 17453 / 100000000000LL);
  }
  int32_t rate_h, rate_v;
  airmouse_project(m, r, &rate_h, &rate_v);
  tighten(&rate_h, &rate_v);
  m->tick_sum[0] += rate_h;
  m->tick_sum[1] += rate_v;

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

  // 회전량 → 커서 이동 (+ 좌우 = 오른쪽, + 위아래 = 아래)
  //   (실제 방향이 반대면 폰 도우미의 '좌우 뒤집기'·'위아래 뒤집기'로 바꿈)
  if (m->straight) airmouse_straighten(m, &sum_h, &sum_v);   // 가로·세로 한쪽만 남김
  smooth_tick(m, &sum_h, &sum_v);                             // 작은 움직임만 부드럽게
  int si = (m->speed >= 0 && m->speed < AM_SPEED_LEVELS) ? m->speed : AM_SPEED_DEFAULT;
  int32_t px = SPEED_PX_PER_DEG[si];
  m->frac_x += turn_to_px16(sum_h, px, m->accel);
  m->frac_y += turn_to_px16(sum_v, px, m->accel);
  int16_t cx = (int16_t)(m->frac_x / 16);    // 픽셀 (나머지는 다음 틱으로)
  int16_t cy = (int16_t)(m->frac_y / 16);
  m->frac_x -= (int32_t)cx * 16;
  m->frac_y -= (int32_t)cy * 16;

  if (m->pending_click) {
    // 클릭: 늦춰 둔 움직임과 이번 움직임을 버리고, 직전 0.3초 동안 이미 내보낸 움직임은 되돌림
    //       → 손목을 튕기기 시작하기 전 자리로 커서가 돌아가서 클릭 (도우미는 이동 뒤에 클릭함)
    //       오른쪽 클릭(버튼)은 손목을 안 튕기므로 되돌리지 않음
    //       다만 손을 멈춘 뒤(안 움직인 0.1초가 있으면) 그 앞의 움직임은 되돌리지 않음
    //       → 커서를 옮기고 멈춘 직후에 튕겨도 마지막으로 옮긴 거리가 없어지지 않음
    if (m->pending_click == 1) {
      int32_t bx = 0, by = 0;
      for (int i = AM_REWIND_TICKS - 1; i >= 0; i--) {
        if (m->hist_dx[i] == 0 && m->hist_dy[i] == 0) break;
        bx -= m->hist_dx[i];
        by -= m->hist_dy[i];
      }
      out->dx = (int16_t)bx;
      out->dy = (int16_t)by;
    }
    clear_hist(m);
    out->click = (uint8_t)m->pending_click;
    m->pending_click = 0;
    drop_motion(m);
    m->freeze = AM_FREEZE_TICKS;
    return 1;
  }
  if (m->freeze > 0) {
    m->freeze--;
    drop_motion(m);
    push_hist(m, 0, 0);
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
  push_hist(m, out->dx, out->dy);
  return 1;
}
