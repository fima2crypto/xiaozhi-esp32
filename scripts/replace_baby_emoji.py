
#!/usr/bin/env python3
import argparse
import struct
from pathlib import Path

HEADER = struct.Struct("<III")
ENTRY = struct.Struct("<32sIIHH")


def checksum(data):
    return sum(data) & 0xFFFF


def read_assets(path):
    raw = Path(path).read_bytes()

    if len(raw) < HEADER.size:
        raise ValueError("Assets header không hợp lệ")

    count, expected_checksum, length = HEADER.unpack_from(raw)

    if length > len(raw) - HEADER.size:
        raise ValueError("Payload bị thiếu")

    payload = raw[HEADER.size:HEADER.size + length]

    if checksum(payload) != expected_checksum:
        raise ValueError("Checksum đầu vào không hợp lệ")

    table_size = count * ENTRY.size
    if table_size > length:
        raise ValueError("Assets table không hợp lệ")

    files = {}

    for i in range(count):
        name, size, offset, width, height = ENTRY.unpack_from(
            payload, i * ENTRY.size
        )
        name = name.split(b"\0", 1)[0].decode("utf-8")

        start = table_size + offset
        end = start + 2 + size

        if not name or name in files or end > length:
            raise ValueError(f"Entry không hợp lệ: {name}")

        if payload[start:start + 2] != b"ZZ":
            raise ValueError(f"Magic ZZ không hợp lệ: {name}")

        files[name] = (
            payload[start + 2:end],
            width,
            height
        )

    return files


def pack_assets(files):
    table = bytearray()
    payload = bytearray()

    for name, (data, width, height) in files.items():
        encoded = name.encode("utf-8")

        if len(encoded) > 32:
            raise ValueError(f"Tên asset quá dài: {name}")

        table.extend(ENTRY.pack(
            encoded, len(data), len(payload), width, height
        ))
        payload.extend(b"ZZ" + data)

    body = table + payload
    return HEADER.pack(len(files), checksum(body), len(body)) + body


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True)
    parser.add_argument("--neutral", required=True)
    parser.add_argument("--happy", required=True)
    parser.add_argument("--laughing", required=True)
    parser.add_argument("--sad", required=True)
    parser.add_argument("--angry", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--max-size", type=lambda x: int(x, 0), default=0)
    args = parser.parse_args()

    original = read_assets(args.input)

    if "neutral.png" not in original or "happy.png" not in original:
        raise ValueError("Không tìm thấy neutral.png hoặc happy.png")

    png_signature = b"\x89PNG\r\n\x1a\n"

    updated = dict(original)
    replacements = {
        "neutral.png": args.neutral,
        "happy.png": args.happy,
        "laughing.png": args.laughing,
        "sad.png": args.sad,
        "angry.png": args.angry,
    }

    for name, path in replacements.items():
        if name not in original:
            raise ValueError(f"Không tìm thấy asset gốc: {name}")

        data = Path(path).read_bytes()
        if not data.startswith(png_signature):
            raise ValueError(f"{path} không phải PNG hợp lệ")

        _, width, height = original[name]
        updated[name] = (data, width, height)

    output_data = pack_assets(updated)

    if args.max_size and len(output_data) > args.max_size:
        raise ValueError(
            f"Assets vượt partition: {len(output_data)} > {args.max_size}"
        )

    Path(args.output).parent.mkdir(parents=True, exist_ok=True)
    Path(args.output).write_bytes(output_data)

    # Đọc lại và xác minh file vừa tạo
    verified = read_assets(args.output)

    if set(verified) != set(original):
        raise ValueError("Danh sách assets đã bị thay đổi")

    for name in original:
        if name in replacements:
            expected = Path(replacements[name]).read_bytes()
            if verified[name][0] != expected:
                raise ValueError(f"Kiểm tra {name} thất bại")
        elif verified[name] != original[name]:
            raise ValueError(f"Asset ngoài dự kiến bị thay đổi: {name}")

    print("THÀNH CÔNG")
    print(f"Assets gốc: {len(original)}")
    print(f"Assets đầu ra: {len(verified)}")
    for name, path in replacements.items():
        print(f"{name}: {Path(path).stat().st_size:,} bytes")
    print(f"File đầu ra: {args.output}")
    print(f"Dung lượng: {len(output_data):,} bytes")
    print("Các assets còn lại: giữ nguyên từng byte")


if __name__ == "__main__":
    main()
