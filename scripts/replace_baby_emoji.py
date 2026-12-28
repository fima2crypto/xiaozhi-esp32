#!/usr/bin/env python3
import argparse
import struct
from pathlib import Path

HEADER = struct.Struct("<III")
ENTRY = struct.Struct("<32sIIHH")
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
GIF_SIGNATURES = (b"GIF87a", b"GIF89a")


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
        name, size, offset, width, height = ENTRY.unpack_from(payload, i * ENTRY.size)
        name = name.split(b"\0", 1)[0].decode("utf-8")
        start = table_size + offset
        end = start + 2 + size
        if not name or name in files or end > length:
            raise ValueError(f"Entry không hợp lệ: {name}")
        if payload[start:start + 2] != b"ZZ":
            raise ValueError(f"Magic ZZ không hợp lệ: {name}")
        files[name] = (payload[start + 2:end], width, height)
    return files


def validate_image(path, data):
    if data.startswith(PNG_SIGNATURE):
        return "PNG"
    if data.startswith(GIF_SIGNATURES):
        if len(data) < 14 or data[-1:] != b";":
            raise ValueError(f"{path}: GIF thiếu header hoặc trailer")
        width, height = struct.unpack_from("<HH", data, 6)
        if width <= 0 or height <= 0 or width > 240 or height > 240:
            raise ValueError(f"{path}: kích thước GIF không hợp lệ: {width}x{height}")
        frame_count = data.count(b",")
        if frame_count < 2:
            raise ValueError(f"{path}: GIF phải có ít nhất 2 frame")
        if b"NETSCAPE2.0" not in data and b"ANIMEXTS1.0" not in data:
            raise ValueError(f"{path}: GIF chưa khai báo loop vô hạn")
        return f"GIF {width}x{height}, {frame_count} frames"
    raise ValueError(f"{path}: chỉ chấp nhận PNG hoặc GIF hợp lệ")


def pack_assets(files):
    table = bytearray()
    payload = bytearray()
    for name, (data, width, height) in files.items():
        encoded = name.encode("utf-8")
        if len(encoded) > 32:
            raise ValueError(f"Tên asset quá dài: {name}")
        table.extend(ENTRY.pack(encoded, len(data), len(payload), width, height))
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
    replacements = {
        "neutral.png": args.neutral,
        "happy.png": args.happy,
        "laughing.png": args.laughing,
        "sad.png": args.sad,
        "angry.png": args.angry,
    }
    updated = dict(original)
    image_types = {}
    for name, path in replacements.items():
        if name not in original:
            raise ValueError(f"Không tìm thấy asset gốc: {name}")
        data = Path(path).read_bytes()
        image_types[name] = validate_image(path, data)
        _, width, height = original[name]
        updated[name] = (data, width, height)

    output_data = pack_assets(updated)
    if args.max_size and len(output_data) > args.max_size:
        raise ValueError(f"Assets vượt partition: {len(output_data)} > {args.max_size}")

    Path(args.output).parent.mkdir(parents=True, exist_ok=True)
    Path(args.output).write_bytes(output_data)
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
        print(f"{name}: {image_types[name]}, {Path(path).stat().st_size:,} bytes")
    print(f"File đầu ra: {args.output}")
    print(f"Dung lượng: {len(output_data):,} bytes")
    print("Các assets còn lại: giữ nguyên từng byte")


if __name__ == "__main__":
    main()
