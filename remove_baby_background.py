
from pathlib import Path
from PIL import Image
from rembg import remove, new_session

BASE_DIR = Path(__file__).resolve().parent
INPUT_DIR = BASE_DIR / "assets" / "baby_emoji"
OUTPUT_DIR = INPUT_DIR / "transparent"

EMOTIONS = [
    "neutral",
    "happy",
    "laughing",
    "sad",
    "angry",
]

def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)

    print("Loading AI model...")
    session = new_session("u2net")

    for emotion in EMOTIONS:
        source = INPUT_DIR / f"{emotion}.png"
        output = OUTPUT_DIR / f"{emotion}.png"

        if not source.exists():
            print(f"SKIP: Missing {source.name}")
            continue

        print(f"Processing: {emotion}.png")

        with Image.open(source) as image:
            image = image.convert("RGBA")
            result = remove(image, session=session)

            result = result.convert("RGBA")
            result.save(output, "PNG")

            alpha = result.getchannel("A")
            print(
                f"  Saved: {output}"
                f" | Size: {result.size}"
                f" | Alpha: {alpha.getextrema()}"
            )

    print("\nDONE: Background removal completed.")

if __name__ == "__main__":
    main()
