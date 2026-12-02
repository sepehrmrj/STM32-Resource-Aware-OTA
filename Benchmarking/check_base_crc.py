import zlib

APP_SIZE = 896 * 1024

old_firmware = open("OTA_Artifacts/firmware_red.bin", "rb").read()

base_crc = zlib.crc32(
    old_firmware.ljust(APP_SIZE, b'\xFF')
) & 0xFFFFFFFF

print(f"Base CRC: 0x{base_crc:08X}")