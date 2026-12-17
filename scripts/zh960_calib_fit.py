#!/usr/bin/env python3
"""Подгонка калибровки тача ZH960 по данным zh960-touch-calib v2 (сырые отсчёты + положение крестов в системе панели).

  scripts/zh960_calib_fit.py [--knee K --gain G] run.json [run2.json ...]

--knee/--gain — нелинейность у края длинной оси, как в параметрах драйвера silead (edge_knee, edge_gain в тысячных; 0 = выкл.):
Y > K заменяется на K + (Y-K)*G/1000 (без зажима: значение может выйти за 1599 — это нормально; в данных датчик у края «сплющен» — последние ~100 единиц сырого Y
соответствуют ~26 px экрана, остальное зона насыщения, и аффинная матрица туда не достаёт).

Печатает: ошибки в пикселях (экран 1280x800) для аффинной модели (это и есть LIBINPUT_CALIBRATION_MATRIX), для квадратичной и
кубической (с контрольной перекрёстной проверкой leave-one-out — чтобы не принять переобучение за улучшение), карту ошибок
по зонам (край/центр) и достижимость самых краёв экрана (куда попадает самое крайнее зафиксированное касание).
Нормировка сырых осей как у libinput: x/(max+1). Оси после DT: X — вдоль короткой стороны панели (0..899), Y — вдоль длинной (0..1599).
"""
import json, sys

NX, NY = 900.0, 1600.0          # диапазоны осей (touchscreen-size-y/x в DT)
PX_U, PX_V = 800.0, 1280.0      # u*800 = y экрана-альбома, v*1280 = (1-x) экрана-альбома


def lsq(A, b):
    n = len(A[0])
    M = [[sum(r[i] * r[j] for r in A) for j in range(n)] for i in range(n)]
    v = [sum(r[i] * bb for r, bb in zip(A, b)) for i in range(n)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(M[k][i])); M[i], M[p] = M[p], M[i]; v[i], v[p] = v[p], v[i]
        for k in range(i + 1, n):
            f = M[k][i] / M[i][i]
            for j in range(i, n):
                M[k][j] -= f * M[i][j]
            v[k] -= f * v[i]
    x = [0.0] * n
    for i in reversed(range(n)):
        x[i] = (v[i] - sum(M[i][j] * x[j] for j in range(i + 1, n))) / M[i][i]
    return x


def feat(deg):
    def f(x, y):
        r = [1.0, x, y]
        if deg >= 2: r += [x * x, x * y, y * y]
        if deg >= 3: r += [x ** 3, x * x * y, x * y * y, y ** 3]
        return r
    return f


def fit(pts, deg, weights=None):
    f = feat(deg)
    A = [f(p['x'], p['y']) for p in pts]
    if weights:
        A = [[a * w for a in row] for row, w in zip(A, weights)]
    cu = lsq(A, [p['u'] * (weights[i] if weights else 1) for i, p in enumerate(pts)])
    cv = lsq(A, [p['v'] * (weights[i] if weights else 1) for i, p in enumerate(pts)])
    return cu, cv


def pred(cu, cv, deg, x, y):
    r = feat(deg)(x, y)
    return sum(c * a for c, a in zip(cu, r)), sum(c * a for c, a in zip(cv, r))


def err_px(cu, cv, deg, p):
    u, v = pred(cu, cv, deg, p['x'], p['y'])
    return ((u - p['u']) * PX_U) ** 2 + ((v - p['v']) * PX_V) ** 2


def stats(errs):
    e = [x ** 0.5 for x in errs]
    e.sort()
    return 'средняя %.1f px, медиана %.1f, 90%% %.1f, макс %.1f' % (sum(e) / len(e), e[len(e) // 2], e[int(len(e) * 0.9)], e[-1])


def remap(y, knee, gain):
    if knee > 0 and y > knee:
        y = knee + (y - knee) * gain / 1000.0
    return y


def main():
    pts = []
    args = sys.argv[1:]
    knee = gain = 0
    while args and args[0].startswith('--'):
        if args[0] == '--knee': knee = int(args[1])
        elif args[0] == '--gain': gain = int(args[1])
        args = args[2:]
    for path in args:
        for t in json.load(open(path))['targets']:
            pts.append({'x': t['raw'][0] / NX, 'y': remap(t['raw'][1], knee, gain) / NY, 'u': t['u'], 'v': t['v'], 'fx': t['fx'], 'fy': t['fy'], 'n': t['n']})
    print('точек: %d  (knee=%d gain=%d)' % (len(pts), knee, gain))
    if len(pts) < 20:
        sys.exit('слишком мало точек')
    base = [(p['u'] - p['x']) ** 2 * PX_U ** 2 + (p['v'] - p['y']) ** 2 * PX_V ** 2 for p in pts]
    print('без коррекции (матрица-единица): ' + stats(base))
    res = {}
    for deg in (1, 2, 3):
        cu, cv = fit(pts, deg)
        res[deg] = (cu, cv)
        e = [err_px(cu, cv, deg, p) for p in pts]
        # leave-one-out
        loo = []
        for i in range(len(pts)):
            rest = pts[:i] + pts[i + 1:]
            a, b = fit(rest, deg)
            loo.append(err_px(a, b, deg, pts[i]))
        print('степень %d (%s): обучение — %s\n            контроль LOO — %s' % (deg, 'аффинная = матрица libinput' if deg == 1 else 'нелинейная', stats(e), stats(loo)))
    cu, cv = res[1]
    print('\nLIBINPUT_CALIBRATION_MATRIX (аффинная): %.4f %.4f %.4f %.4f %.4f %.4f' % (cu[1], cu[2], cu[0], cv[1], cv[2], cv[0]))
    # зоны: край (до 8 % по любой стороне) и центр
    zones = {'край': [], 'центр': []}
    for p in pts:
        edge = p['fx'] < 0.08 or p['fx'] > 0.92 or p['fy'] < 0.12 or p['fy'] > 0.88
        zones['край' if edge else 'центр'].append(err_px(cu, cv, 1, p))
    for k, v in zones.items():
        if v:
            print('зона %s (%d точек), аффинная: %s' % (k, len(v), stats(v)))
    # шум повторов: ближайшие по целям точки (парные касания одной цели) — показывают предел точности пальца
    # достижимость краёв: куда попадает минимальное/максимальное сырое значение
    xs = [p['x'] for p in pts]; ys = [p['y'] for p in pts]
    print('\nсырой диапазон: X %.1f..%.1f (из 900), Y %.1f..%.1f (из 1600)' % (min(xs) * NX, max(xs) * NX, min(ys) * NY, max(ys) * NY))
    for name, x, y in (('X мин', min(xs), 0.5), ('X макс', max(xs), 0.5), ('Y мин', 0.5, min(ys)), ('Y макс', 0.5, max(ys))):
        u, v = pred(cu, cv, 1, x, y)
        print('  крайнее касание %-7s -> u=%.4f v=%.4f; до края экрана: по u %.0f px (из 800), по v %.0f px (из 1280)' % (name, u, v, min(u, 1 - u) * PX_U, min(v, 1 - v) * PX_V))
    print('Шторка Phosh открывается, если касание начинается в пределах ~32 px от края; значения выше — край недостижим.')


main()
