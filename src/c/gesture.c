// gesture.c — 손 제스처 실시간 인식
// 방식: 기준 자세에서 크게 벗어나는 순간을 잡고, 그 앞뒤 0.5초 움직임을
//       미리 기록해 둔 기준들(gesture_templates.h)과 비교해 가장 가까운 것으로 정함.
//       (선택은 제스처 대신 시계 버튼으로 함)
#include "gesture.h"
#include "gesture_templates.h"

static const char *NAMES[G_COUNT + 1] = { "LEFT", "RIGHT", "UP", "DOWN", "NONE" };

// 내 기준 (제스처 보정으로 등록, 폰 도우미가 보내 줌)
static const int16_t (*s_extra)[G_WIN][3] = 0;
static const uint8_t *s_extra_label = 0;
static int s_extra_count = 0;

// 제스처 이름 돌려주기
const char *gesture_name(int g) {
  return (g >= 0 && g <= G_NONE) ? NAMES[g] : "?";
}

// 내 기준 알려 주기
void gesture_set_extra(const int16_t (*tpl)[G_WIN][3], const uint8_t *labels, int count) {
  s_extra = tpl;
  s_extra_label = labels;
  s_extra_count = count;
}

// 인식기 비우기
void gesture_reset(GestureState *s) {
  s->n = 0;
  s->capturing = 0;
  s->cool_until = 0;
}

// 샘플 번호 i의 값 (링 버퍼에서 꺼냄)
static const int16_t *at(const GestureState *s, uint32_t i) {
  return s->ring[i & (G_RING - 1)];
}

// 두 움직임(각 50샘플 × 3축)의 차이: 앞뒤로 조금씩 밀어 보며 가장 작은 평균 절댓값 차이
static int32_t window_distance(const int16_t (*p)[3], const int16_t (*q)[3]) {
  int32_t best = INT32_MAX;
  for (int sh = -G_SHIFT; sh <= G_SHIFT; sh++) {
    int32_t sum = 0;
    int len = G_WIN - (sh < 0 ? -sh : sh);
    for (int i = 0; i < len; i++) {
      const int16_t *a = (sh >= 0) ? p[i + sh] : p[i];
      const int16_t *b = (sh >= 0) ? q[i] : q[i - sh];
      for (int k = 0; k < 3; k++) {
        int32_t d = (int32_t)a[k] - b[k];
        sum += d < 0 ? -d : d;
      }
    }
    int32_t mean = sum / (len * 3);
    if (mean < best) best = mean;
  }
  return best;
}

// 잘라 낸 움직임을 기준들과 비교해서 판단
static void classify(const int16_t (*win)[3], GestureResult *out, int exclude) {
  // 가장 가까운 기준 찾기
  int32_t bd = INT32_MAX;
  int bl = -1;
  for (int t = 0; t < G_TEMPLATE_COUNT; t++) {
    if (t == exclude) continue;
    int32_t d = window_distance(win, G_TEMPLATES[t]);
    if (d < bd) { bd = d; bl = G_TEMPLATE_LABEL[t]; }
  }
  // 내 기준도 같이 비교
  for (int t = 0; t < s_extra_count; t++) {
    int32_t d = window_distance(win, s_extra[t]);
    if (d <= bd) { bd = d; bl = s_extra_label[t]; }   // 동점이면 내 기준 우선
  }
  out->gesture = bl;
  out->distance = bd;
}

// 값 한 개 넣기
int gesture_push(GestureState *s, int16_t x, int16_t y, int16_t z, GestureResult *out, int exclude) {
  uint32_t i = s->n;
  int16_t *slot = s->ring[i & (G_RING - 1)];
  slot[0] = x; slot[1] = y; slot[2] = z;
  s->n++;

  if (s->capturing) {
    // 시작점 뒤 값이 다 모이면 잘라서 판단
    if (i + 1 >= s->trig_at + G_POST) {
      int16_t win[G_WIN][3];
      for (int k = 0; k < G_WIN; k++) {
        const int16_t *v = at(s, s->trig_at - G_PRE + k);
        for (int c = 0; c < 3; c++) win[k][c] = (int16_t)(v[c] - s->base[c]);
      }
      s->capturing = 0;
      s->cool_until = s->n + G_COOLDOWN;
      for (int k = 0; k < G_WIN; k++)
        for (int c = 0; c < 3; c++) s->last_win[k][c] = win[k][c];
      classify((const int16_t (*)[3])win, out, exclude);
      return 1;
    }
    return 0;
  }

  // 기준 자세를 잡을 만큼 값이 쌓이지 않았거나 쉬는 중이면 감지 안 함
  if (i < G_BASE_FROM || s->n <= s->cool_until) return 0;

  // 기준 자세 = 0.6초 전 ~ 0.3초 전 평균
  int32_t sum[3] = { 0, 0, 0 };
  for (uint32_t k = i - G_BASE_FROM; k < i - G_BASE_TO; k++) {
    const int16_t *v = at(s, k);
    for (int c = 0; c < 3; c++) sum[c] += v[c];
  }
  int32_t base[3], dist2 = 0;
  for (int c = 0; c < 3; c++) {
    base[c] = sum[c] / (G_BASE_FROM - G_BASE_TO);
    int32_t d = (int32_t)slot[c] - base[c];
    dist2 += d * d;
  }

  // 크게 벗어났으면 제스처 시작
  if (dist2 > (int32_t)G_TRIG_MG * G_TRIG_MG) {
    s->capturing = 1;
    s->trig_at = i;
    for (int c = 0; c < 3; c++) s->base[c] = base[c];
  }
  return 0;
}
