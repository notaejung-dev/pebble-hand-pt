// gesture.h — 손 제스처 실시간 인식 (시계 기능과 분리된 순수 C 코드, PC에서도 시험 가능)
#pragma once
#include <stdint.h>

// ── 인식 설정값 (tools/make_templates.py 와 반드시 같아야 함) ──
#define G_TRIG_MG      2500   // 기준 자세에서 이만큼(mg) 벗어나면 제스처 시작으로 봄
#define G_BASE_FROM    60     // 기준 자세 = 0.6초 전 ~
#define G_BASE_TO      30     //            0.3초 전 평균
#define G_PRE          15     // 시작점 앞 0.15초부터
#define G_POST         35     // 시작점 뒤 0.35초까지 잘라서 비교 (총 50샘플)
#define G_WIN          (G_PRE + G_POST)
#define G_SHIFT        5      // 비교할 때 앞뒤로 최대 0.05초씩 밀어 봄
#define G_COOLDOWN     80     // 판단 후 0.8초 동안은 새로 감지하지 않음 (손 되돌리는 동작 무시)
#define G_RING         128    // 최근 값 보관 크기 (2의 거듭제곱)

// 제스처 종류 (G_NONE = 평소 손짓: 이 기준과 가장 가까우면 아무것도 안 함)
typedef enum { G_LEFT = 0, G_RIGHT, G_UP, G_DOWN, G_COUNT, G_NONE = G_COUNT } GestureId;

// 판단 결과
typedef struct {
  int gesture;     // GestureId (G_NONE 이면 평소 손짓으로 보고 무시), 판단 없으면 -1
  int distance;    // 가장 가까운 기준과의 차이 (작을수록 비슷)
} GestureResult;

// 인식기 상태 (전역 하나만 씀)
typedef struct {
  int16_t ring[G_RING][3];   // 최근 값 (x, y, z)
  uint32_t n;                // 지금까지 들어온 샘플 수
  int capturing;             // 1이면 시작점 뒤 값을 모으는 중
  uint32_t trig_at;          // 시작점 샘플 번호
  int32_t base[3];           // 시작점에서 잡은 기준 자세
  uint32_t cool_until;       // 이 샘플 번호 전까지는 감지 안 함
  int16_t last_win[G_WIN][3];// 마지막으로 잘라 낸 움직임 (제스처 보정 때 내 기준으로 저장)
} GestureState;

// 제스처 이름 ("LEFT" 등)
const char *gesture_name(int g);

// 내 기준(제스처 보정으로 등록한 것) 알려 주기: 기본 기준과 함께 비교함. count=0 이면 없음
void gesture_set_extra(const int16_t (*tpl)[G_WIN][3], const uint8_t *labels, int count);

// 인식기 초기화
void gesture_reset(GestureState *s);

// 값 한 개 넣기. 판단이 끝나면 1을 돌려주고 out에 결과를 채움
// exclude: 비교에서 뺄 기준 번호 (시험용, 앱에서는 -1)
int gesture_push(GestureState *s, int16_t x, int16_t y, int16_t z, GestureResult *out, int exclude);
