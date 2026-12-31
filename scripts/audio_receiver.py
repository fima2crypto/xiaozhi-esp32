import socket
import wave

HOST = "0.0.0.0"
PORT = 8000
DURATION = 10

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.bind((HOST, PORT))
sock.settimeout(1)

print("Dang nhan audio UDP...")

audio = bytearray()

try:
    while len(audio) < 16000 * 2 * DURATION:
        try:
            data, addr = sock.recvfrom(4096)
            audio.extend(data)
        except socket.timeout:
            continue
finally:
    sock.close()

with wave.open("mic_test.wav", "wb") as wav:
    wav.setnchannels(1)
    wav.setsampwidth(2)
    wav.setframerate(16000)
    wav.writeframes(audio)

print("Da luu mic_test.wav")