
from PIL import Image
from pathlib import Path
import math

BASE_DIR = Path(__file__).resolve().parent
INPUT_DIR = BASE_DIR / "assets" / "baby_emoji"
OUTPUT_DIR = INPUT_DIR / "gif"

EMOTIONS = ["neutral", "happy", "laughing", "sad", "angry"]

FRAME_COUNT = 16
FRAME_DURATION = 100

def make_frame(image, emotion, index):
    t = 2 * math.pi * index / FRAME_COUNT

    # Chuyển động nhẹ, giữ nguyên khuôn mặt và biểu cảm gốc.
    if emotion == "neutral":
        scale = 1.0 + 0.018 * math.sin(t)
        dx, dy = 0, 0

    elif emotion == "happy":
        scale = 1.0
        dx = 2 * math.sin(t)
        dy = 1.5 * math.cos(t)

    elif emotion == "laughing":
        scale = 1.0 + 0.012 * math.sin(t)
        dx = 0
        dy = -4 * max(0, math.sin(t))

    elif emotion == "sad":
        scale = 1.0
        dx = 0
        dy = 2 * (1 - math.cos(t)) / 2

    elif emotion == "angry":
        scale = 1.0
        dx = 2.5 * math.sin(2 * t)
        dy = 0

    else:
        scale = 1.0
        dx, dy = 0, 0

    width, height = image.size
    new_size = (
        max(1, round(width * scale)),
        max(1, round(height * scale))
    )

    subject = image.resize(new_size, Image.Resampling.LANCZOS)

    # Dùng nền trong suốt để tránh viền đen khi dịch chuyển.
    frame = Image.new("RGBA", (width, height), (0, 0, 0, 0))

    x = round((width - new_size[0]) / 2 + dx)
    y = round((height - new_size[1]) / 2 + dy)

    frame.alpha_composite(subject, (x, y))
    return frame

def create_gif(emotion):
    source = INPUT_DIR / f"{emotion}.png"

    if not source.exists():
        raise FileNotFoundError(f"Không tìm thấy: {source}")

    image = Image.open(source).convert("RGBA")
    frames = [
        make_frame(image, emotion, i)
        for i in range(FRAME_COUNT)
    ]

    output = OUTPUT_DIR / f"{emotion}.gif"

    frames[0].save(
        output,
        save_all=True,
        append_images=frames[1:],
        duration=FRAME_DURATION,
        loop=0,
        disposal=2,
        optimize=False
    )

    check = Image.open(output)
    print(
        f"OK: {emotion}.gif | "
        f"{check.size[0]}x{check.size[1]} | "
        f"{check.n_frames} frames | "
        f"{output.stat().st_size:,} bytes"
    )

def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)

    for emotion in EMOTIONS:
        create_gif(emotion)

    print("\nHOAN THANH: Da tao 5 file GIF.")

if __name__ == "__main__":
    main()
