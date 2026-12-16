// airmouse.c — 에어 마우스 계산
#include "airmouse.h"

// 속도 단계별 배율 (÷16). 기울기 230mg(약 13도)일 때 3단계에서 1초에 약 750픽셀
static const int32_t SPEED_MUL[AM_SPEED_LEVELS] = { 1, 2, 3, 4, 6 };
// 클릭 감도 단계별 흔들림 기준 (mg). 0단계 = 세게 굽혀야 클릭, 3단계 = 살짝만 굽혀도 클릭
// (기록해 둔 평소 손짓 40개의 순간 흔들림이 583~1685 → 기본 1단계 1700 은 그보다 조금 위)
static const int CLICK_THR[AM_CLICK_LEVELS] = { 2400, 1700, 1200, 800 };

int airmouse_click_threshold(int level) {
  if (level < 0) level = 0;
  if (level >= AM_CLICK_LEVELS) level = AM_CLICK_LEVELS - 1;
  return CLICK_THR[level];
}

void airmouse_reset(AirMouse *m) {
  int speed = m->speed, cl = m->click_level;
  for (int k = 0; k < 3; k++) { m->lp[k] = 0; m->neutral[k] = 0; }
  m->n = 0;
  m->has_neutral = 0;
  m->paused = 0;
  m->speed = speed;
  m->click_level = cl;
  m->click_block_until = 0;
  m->freeze = 0;
  m->pending_click = 0;
  m->pend_dx = m->pend_dy = 0;
  m->frac_x = m->frac_y = 0;
  m->peak = m->last_peak = 0;
}

// 지금 자세를 기준으로
static void set_neutral(AirMouse *m) {
  for (int k = 0; k < 3; k++) m->neutral[k] = m->lp[k] / 16;
  m->has_neutral = 1;
  m->pend_dx = m->pend_dy = 0;
  m->frac_x = m->frac_y = 0;
}

void airmouse_toggle_pause(AirMouse *m) {
  if (m->paused) {
    m->paused = 0;
    set_neutral(m);            // 다시 시작: 지금 자세가 새 기준
  } else {
    m->paused = 1;
    m->pend_dx = m->pend_dy = 0;
  }
}

void airmouse_right_click(AirMouse *m) {
  m->pending_click = 2;
  m->pend_dx = m->pend_dy = 0;  // 버튼 누를 때 흔들린 움직임 버림
  m->freeze = AM_FREEZE_TICKS;
}

// 기울기(mg) → 0.1초 이동량(×16): 멈춤 구간을 빼고, 작게 기울이면 더 천천히 (세밀 조절)
static int32_t tilt_to_speed(int32_t d, int32_t mul) {
  int32_t a = d < 0 ? -d : d;
  if (a <= AM_DEADZONE) return 0;
  a -= AM_DEADZONE;
  int32_t v = a + (a * a) / 300;      // 1 + a/300 배: 작은 기울기는 느리게, 큰 기울기는 빠르게
  v = v * mul;                        // 0.1초 이동 픽셀 ×16 (배율이 ÷16)
  return d < 0 ? -v : v;
}

int airmouse_sample(AirMouse *m, int16_t x, int16_t y, int16_t z, AirMouseOut *out) {
  int32_t a[3] = { x, y, z };

  // 1) 천천히 따라가는 평균 (중력 방향, 약 0.08초 반응)
  if (m->n == 0) {
    for (int k = 0; k < 3; k++) m->lp[k] = a[k] * 16;
  } else {
    for (int k = 0; k < 3; k++) m->lp[k] += (a[k] * 16 - m->lp[k]) / 8;
  }
  m->n++;

  // 2) 순간 흔들림 = 지금 값 - 평균 (세 축 절댓값 합)
  int32_t hp = 0;
  for (int k = 0; k < 3; k++) {
    int32_t d = a[k] - m->lp[k] / 16;
    hp += d < 0 ? -d : d;
  }
  if (hp > m->peak) m->peak = (int)hp;

  // 3) 왼쪽 클릭: 흔들림이 기준을 넘고, 직전 클릭에서 0.3초 지났을 때
  if (m->has_neutral && !m->paused && m->n >= m->click_block_until &&
      hp > airmouse_click_threshold(m->click_level)) {
    m->pending_click = 1;
    m->click_block_until = m->n + AM_CLICK_GAP;
  }

  // 4) 켜고 0.3초 뒤 기준 자세 잡기
  if (!m->has_neutral && m->n >= AM_SETTLE) set_neutral(m);

  if (m->n % AM_TICK != 0) return 0;

  // ── 0.1초마다 ──
  out->dx = out->dy = 0;
  out->click = 0;
  m->last_peak = m->peak;
  m->peak = 0;
  if (!m->has_neutral || m->paused) {
    m->pending_click = 0;
    return 1;
  }

  // 기울기 → 이번 0.1초 이동량
  //   팔뚝을 들면(시계 3시 쪽이 위로) x 가 줄어듦 → 커서 위로 (dy 음수)
  //   팔뚝을 비틀어 시계 12시 쪽이 위로 가면 y 가 줄어듦 → 커서 오른쪽 (dx 양수)
  //   (방향이 반대면 폰 도우미에서 뒤집기)
  int32_t mul = SPEED_MUL[(m->speed >= 0 && m->speed < AM_SPEED_LEVELS) ? m->speed : 2];
  int32_t dxs = tilt_to_speed(-(m->lp[1] / 16 - m->neutral[1]), mul);
  int32_t dys = tilt_to_speed(m->lp[0] / 16 - m->neutral[0], mul);
  m->frac_x += dxs;
  m->frac_y += dys;
  int16_t cx = (int16_t)(m->frac_x / 16);    // 배율이 ÷16 → 픽셀 (나머지는 다음 틱으로)
  int16_t cy = (int16_t)(m->frac_y / 16);
  m->frac_x -= (int32_t)cx * 16;
  m->frac_y -= (int32_t)cy * 16;

  if (m->pending_click) {
    // 클릭: 늦춰 둔 움직임과 이번 움직임을 버리고 잠깐 멈춤 → 커서가 제자리에서 클릭
    out->click = (uint8_t)m->pending_click;
    m->pending_click = 0;
    m->pend_dx = m->pend_dy = 0;
    m->frac_x = m->frac_y = 0;
    m->freeze = AM_FREEZE_TICKS;
    return 1;
  }
  if (m->freeze > 0) {
    m->freeze--;
    m->pend_dx = m->pend_dy = 0;
    m->frac_x = m->frac_y = 0;
    return 1;
  }
  // 0.1초 늦게 내보냄 (다음 틱에 클릭이 잡히면 이 움직임은 버려짐)
  out->dx = m->pend_dx;
  out->dy = m->pend_dy;
  m->pend_dx = cx;
  m->pend_dy = cy;
  return 1;
}
