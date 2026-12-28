"""在默认 1024×768 虚拟输出中按程序图标定位菜单行，不依赖界面语言。"""
import sys
from pathlib import Path
from PIL import Image

SIDE = 16
screen = Image.open('desktop.png').convert('RGB')
assert screen.size == (1024, 768)
logo = Image.open(Path(__file__).resolve().parents[2]/f'brand/icons/{SIDE}.png').convert('RGBA')
# 只比图标不透明的部分，菜单底色和选中色不影响。
solid = [(x, y, logo.getpixel((x, y))[:3]) for x in range(SIDE) for y in range(SIDE) if logo.getpixel((x, y))[3] > 240]


def foot(x, y):
    r, g, b = screen.getpixel((x, y))
    return r > 200 and r > b+110


def difference(x, y):
    return sum(abs(a-b) for i, j, want in solid for a, b in zip(screen.getpixel((x+i, y+j)), want))/len(solid)/3


# 逐点先看右下角的橙色脚丫，再整体比较；相邻的命中取最像的一个。
items = []
for y in range(40, 744):
    for x in range(396, 804):
        if foot(x+11, y+14) and (score := difference(x, y)) < 24:
            if items and y-items[-1][1] < SIDE:
                if score < items[-1][2]:
                    items[-1] = (x, y, score)
            else:
                items.append((x, y, score))
assert len(items) == int(sys.argv[1]), items
for x, y, _ in items:
    print(f'{x+45},{y+8}')
