
from pathlib import Path
from PIL import Image
import math

BASE_DIR = Path(__file__).resolve().parent

INPUT_DIR = BASE_DIR / "assets/baby_emoji/transparent"
OUTPUT_DIR = BASE_DIR / "assets/baby_emoji/gif_transparent"

EMOTIONS = [
    "neutral",
    "happy",
    "laughing",
    "sad",
    "angry",
]

SIZE = (200, 200)
FRAME_COUNT = 16
FRAME_DURATION = 100

# Alpha threshold: GIF chỉ hỗ trợ trong suốt hoàn toàn hoặc không trong suốt.
ALPHA_THRESHOLD = 96


def transform_image(source, emotion, frame):
    """Tạo một frame chuyển động từ ảnh PNG nền trong suốt."""

    phase = 2 * math.pi * frame / FRAME_COUNT

    scale = 1.0
    dx = 0
    dy = 0
    angle = 0

    if emotion == "neutral":
        # Hít thở nhẹ
        scale = 1.0 + 0.025 * math.sin(phase)

    elif emotion == "happy":
        # Lắc đầu nhẹ và nhún lên xuống
        angle = 2.0 * math.sin(phase)
        dy = round(-2 * abs(math.sin(phase)))

    elif emotion == "laughing":
        # Cười và nhún người
        scale = 1.0 + 0.025 * abs(math.sin(phase))
        dy = round(-5 * abs(math.sin(phase)))

    elif emotion == "sad":
        # Cúi đầu nhẹ
        angle = -1.5 + 1.5 * math.sin(phase)
        dy = round(2 * abs(math.sin(phase)))

    elif emotion == "angry":
        # Rung nhẹ khi tức giận
        dx = round(3 * math.sin(phase * 2))
        angle = 1.5 * math.sin(phase * 2)

    width = round(SIZE[0] * scale)
    height = round(SIZE[1] * scale)

    resized = source.resize(
        (width, height),
        Image.Resampling.LANCZOS
    )

    resized = resized.rotate(
        angle,
        resample=Image.Resampling.BICUBIC,
        expand=False
    )

    canvas = Image.new("RGBA", SIZE, (0, 0, 0, 0))

    x = (SIZE[0] - width) // 2 + dx
    y = (SIZE[1] - height) // 2 + dy

    canvas.alpha_composite(resized, (x, y))

    return canvas


def create_shared_palette(images):
    """Tạo palette chung để hạn chế nhấp nháy màu giữa các frame."""

    sample = Image.new(
        "RGB",
        (SIZE[0] * len(images), SIZE[1]),
        (0, 0, 0)
    )

    for i, image in enumerate(images):
        rgb = image.convert("RGB")
        sample.paste(rgb, (i * SIZE[0], 0))

    return sample.quantize(colors=255)


def convert_to_gif_frame(image, palette):
    """Chuyển RGBA thành GIF với một màu trong suốt."""

    rgba = image.convert("RGBA")
    alpha = rgba.getchannel("A")

    mask = alpha.point(
        lambda value: 255 if value >= ALPHA_THRESHOLD else 0
    )

    frame = rgba.convert("RGB").quantize(
        palette=palette,
        dither=Image.Dither.NONE
    )

    # Palette index 255 dành riêng cho transparency.
    pixels = frame.load()
    mask_pixels = mask.load()

    for y in range(SIZE[1]):
        for x in range(SIZE[0]):
            if mask_pixels[x, y] == 0:
                pixels[x, y] = 255

    frame.info["transparency"] = 255
    frame.info["duration"] = FRAME_DURATION

    return frame


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)

    # Đọc 5 ảnh PNG đã tách nền.
    sources = {}

    for emotion in EMOTIONS:
        path = INPUT_DIR / f"{emotion}.png"

        if not path.exists():
            raise FileNotFoundError(
                f"Missing input image: {path}"
            )

        image = Image.open(path).convert("RGBA")

        if image.size != SIZE:
            raise ValueError(
                f"{emotion}: expected {SIZE}, got {image.size}"
            )

        sources[emotion] = image

    # Palette chung cho cả 5 biểu cảm.
    palette = create_shared_palette(
        list(sources.values())
    )

    for emotion in EMOTIONS:
        print(f"Creating {emotion}.gif ...")

        source = sources[emotion]
        frames = []

        for i in range(FRAME_COUNT):
            rgba_frame = transform_image(
                source,
                emotion,
                i
            )

            gif_frame = convert_to_gif_frame(
                rgba_frame,
                palette
            )

            frames.append(gif_frame)

        output = OUTPUT_DIR / f"{emotion}.gif"

        frames[0].save(
            output,
            format="GIF",
            save_all=True,
            append_images=frames[1:],
            duration=FRAME_DURATION,
            loop=0,
            disposal=2,
            transparency=255,
            optimize=False
        )

        print(f"  Saved: {output}")
        print(f"  Frames: {FRAME_COUNT}")
        print(f"  Duration: {FRAME_COUNT * FRAME_DURATION} ms")

    print("\nDONE: All 5 transparent GIFs created.")


if __name__ == "__main__":
    main()
