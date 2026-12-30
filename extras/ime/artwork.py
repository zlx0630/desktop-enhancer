"""生成输入法的深色面板、九宫格选中背景和菜单图标。"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

out = Path(__file__).with_name("liquid-vertical")
scale = 4


def rounded(canvas, box, radius, fill):
    left, top, right, bottom = (round(n * scale) for n in box)
    ImageDraw.Draw(canvas).rounded_rectangle(
        (left, top, right - 1, bottom - 1), radius * scale, fill
    )


def save(canvas, name):
    size = (canvas.width // scale, canvas.height // scale)
    canvas.resize(size, Image.Resampling.LANCZOS).save(out / name)


def arrow(name, size, points):
    canvas = Image.new("RGBA", (size * scale, size * scale))
    ImageDraw.Draw(canvas).polygon(
        [(x * scale, y * scale) for x, y in points], fill="#eaeaea"
    )
    save(canvas, name)


panel = Image.new("RGBA", (96 * scale, 96 * scale))
rounded(panel, (16, 19, 80, 83), 14, (0, 0, 0, 85))
panel = panel.filter(ImageFilter.GaussianBlur(5 * scale))
rounded(panel, (16, 16, 80, 80), 14, "#2c3034")
save(panel, "panel.png")

row = Image.new("RGBA", (64 * scale, 32 * scale))
rounded(row, (0, 0, 64, 32), 8, "#4b5256")
save(row, "menu.png")
rounded(row, (6, 7, 9, 25), 1.5, "#88d2b4")
save(row, "highlight.png")

arrow("prev.png", 22, [(15, 4), (7, 11), (15, 18)])
arrow("next.png", 22, [(7, 4), (15, 11), (7, 18)])
arrow("arrow.png", 16, [(5, 3), (11, 8), (5, 13)])

radio = Image.new("RGBA", (16 * scale, 16 * scale))
rounded(radio, (1, 1, 15, 15), 7, "#434a4e")
rounded(radio, (4, 4, 12, 12), 4, "#88d2b4")
save(radio, "radio.png")

Image.new("RGBA", (3, 1), (229, 229, 229, 20)).save(out / "line.png")
