#!/usr/bin/env python3
# make_templates.py — data/*.csv 기록으로 제스처 비교 기준(src/c/gesture_templates.h)과
#                     PC 시험용 입력(tests/streams.txt)을 만든다.
# 계산 방식은 src/c/gesture.c 와 똑같이 맞춰야 한다 (정수 나눗셈은 C처럼 0 쪽으로 버림).
import csv, glob, os, statistics

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LABELS = ["LEFT", "RIGHT", "UP", "DOWN"]
UNUSED = {"CLAP"}   # 예전에 기록했지만 지금은 인식하지 않는 동작 (선택은 버튼으로)

# gesture.h 와 같은 값
TRIG, BASE_FROM, BASE_TO, PRE, POST = 2500, 60, 30, 15, 35

# 동작이 기록 시간 안에 안 들어간 기록 (파일이름, 기록번호)
SKIP = {("session1.csv", 20)}


def c_div(a, b):
    """C의 정수 나눗셈 (0 쪽으로 버림)"""
    q = abs(a) // abs(b)
    return q if (a >= 0) == (b >= 0) else -q


def load():
    """기록 파일들을 읽어 [(이름, 라벨, [(x,y,z), ...])] 로 돌려줌"""
    caps = []
    for path in sorted(glob.glob(os.path.join(ROOT, "data", "*.csv"))):
        fname = os.path.basename(path)
        rows = {}
        with open(path, newline="") as f:
            for r in csv.DictReader(f):
                cid = int(r["id"])
                rows.setdefault(cid, {"label": r["label"], "s": []})
                rows[cid]["s"].append((int(r["x"]), int(r["y"]), int(r["z"])))
        for cid, v in sorted(rows.items()):
            if (fname, cid) in SKIP:
                continue
            caps.append((f"{fname}#{cid}", v["label"], v["s"]))
    return caps


def make_stream(samples):
    """앱이 계속 켜져 있던 것처럼: 버튼 누를 때 흔들린 앞 0.1초를 빼고,
    앞에 정지 자세(0.15~0.35초 중앙값) 0.6초를 붙임"""
    rest = tuple(int(statistics.median(s[k] for s in samples[15:35])) for k in range(3))
    return [rest] * 60 + samples[10:]


def find_window(stream):
    """gesture.c 와 같은 방법으로 시작점을 찾고 기준 자세를 뺀 50샘플을 돌려줌"""
    for i in range(BASE_FROM, len(stream)):
        seg = stream[i - BASE_FROM:i - BASE_TO]
        base = [c_div(sum(v[k] for v in seg), BASE_FROM - BASE_TO) for k in range(3)]
        d2 = sum((stream[i][k] - base[k]) ** 2 for k in range(3))
        if d2 > TRIG * TRIG:
            if i + POST > len(stream):
                return None
            return [tuple(stream[i - PRE + j][k] - base[k] for k in range(3)) for j in range(PRE + POST)]
    return None


def main():
    caps = load()
    tpl = []          # (이름, 라벨번호, 창)
    streams = []      # PC 시험용
    for name, label, s in caps:
        if label in UNUSED:
            continue
        st = make_stream(s)
        if label not in LABELS:
            streams.append((name, label, -1, st))   # NONE 은 기준으로 쓰지 않음 (시험에만 씀)
            continue
        w = find_window(st)
        if w is None:
            print(f"경고: {name} {label} 시작점 못 찾음 (동작이 기록 끝에 잘림) — 기준과 시험에서 뺌")
            continue
        streams.append((name, label, len(tpl), st))
        tpl.append((name, LABELS.index(label), w))

    # 비교 기준 헤더 파일
    out = os.path.join(ROOT, "src", "c", "gesture_templates.h")
    with open(out, "w") as f:
        f.write("// 자동 생성 파일 — tools/make_templates.py 로 다시 만들 것 (직접 고치지 말 것)\n")
        f.write("#pragma once\n#include <stdint.h>\n#include \"gesture.h\"\n\n")
        f.write(f"#define G_TEMPLATE_COUNT {len(tpl)}\n\n")
        f.write("static const uint8_t G_TEMPLATE_LABEL[G_TEMPLATE_COUNT] = {\n  ")
        f.write(", ".join(str(t[1]) for t in tpl))
        f.write("\n};\n\n")
        f.write("static const int16_t G_TEMPLATES[G_TEMPLATE_COUNT][G_WIN][3] = {\n")
        for name, lab, w in tpl:
            f.write(f"  // {name} {LABELS[lab]}\n  {{")
            f.write(",".join("{%d,%d,%d}" % v for v in w))
            f.write("},\n")
        f.write("};\n")

    # PC 시험용 입력: "이름 라벨 기준번호 샘플수" 다음 줄부터 x y z
    out2 = os.path.join(ROOT, "tests", "streams.txt")
    with open(out2, "w") as f:
        for name, label, ti, st in streams:
            f.write(f"{name} {label} {ti} {len(st)}\n")
            for v in st:
                f.write("%d %d %d\n" % v)

    counts = {l: sum(1 for t in tpl if t[1] == i) for i, l in enumerate(LABELS)}
    print(f"기준 {len(tpl)}개 {counts}, 시험 입력 {len(streams)}개")


if __name__ == "__main__":
    main()
