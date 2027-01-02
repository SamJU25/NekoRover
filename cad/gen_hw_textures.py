"""Generates crisp procedural PCB silkscreen, IC laser-etch, LiPo pouch, and capacitor textures."""
import os
from PIL import Image, ImageDraw, ImageFont

OUT_DIR = r"D:\Projects\NekoRover\cad\textures"
os.makedirs(OUT_DIR, exist_ok=True)


def get_font(size, bold=False):
    candidates = [
        r"C:\Windows\Fonts\consolab.ttf" if bold else r"C:\Windows\Fonts\consola.ttf",
        r"C:\Windows\Fonts\arialbd.ttf" if bold else r"C:\Windows\Fonts\arial.ttf",
    ]
    for p in candidates:
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, size)
            except Exception:
                pass
    return ImageFont.load_default()


def make_esp32_rf_tex():
    img = Image.new("RGB", (512, 512), (178, 184, 190))
    d = ImageDraw.Draw(img)
    # Brushed subtle horizontal grain
    for y in range(0, 512, 2):
        c = 175 + ((y * 7) % 9)
        d.line([(0, y), (512, y)], fill=(c, c + 4, c + 8))
    d.rectangle([18, 18, 494, 494], outline=(135, 140, 146), width=4)
    # Espressif laser-etched logo & markings
    d.ellipse([216, 48, 296, 128], outline=(82, 86, 92), width=6)
    d.arc([230, 62, 282, 114], 200, 340, fill=(82, 86, 92), width=5)
    d.text((74, 160), "ESP32-S3-WROOM-1", fill=(68, 72, 78), font=get_font(38, True))
    d.text((130, 218), "N16R8  2.4GHz", fill=(86, 90, 96), font=get_font(30, False))
    d.text((140, 266), "Wi-Fi + BLE 5", fill=(94, 98, 104), font=get_font(26, False))
    # QR / DataMatrix block
    for r in range(7):
        for c in range(7):
            if (r * 3 + c * 5) % 2 == 0 or r in (0, 6) or c == 0:
                d.rectangle([74 + c * 14, 338 + r * 14, 86 + c * 14, 350 + r * 14], fill=(78, 82, 88))
    d.text((196, 350), "FCC ID: 2AC7Z", fill=(92, 96, 102), font=get_font(24, False))
    d.text((196, 386), "CE  RoHS  16MB", fill=(92, 96, 102), font=get_font(24, False))
    img.save(os.path.join(OUT_DIR, "esp32_rf.png"))


def make_lipo_label_tex():
    img = Image.new("RGB", (512, 320), (196, 202, 208))
    d = ImageDraw.Draw(img)
    for y in range(0, 320, 2):
        c = 192 + ((y * 5) % 8)
        d.line([(0, y), (512, y)], fill=(c, c + 3, c + 7))
    d.rectangle([28, 26, 484, 294], outline=(70, 74, 80), width=4)
    d.text((48, 46), "802540  Li-Po", fill=(38, 42, 48), font=get_font(44, True))
    d.text((48, 108), "3.7V  600mAh  25C", fill=(32, 36, 42), font=get_font(38, True))
    d.text((48, 166), "2.22Wh  HIGH DISCHARGE", fill=(65, 70, 76), font=get_font(26, False))
    d.text((48, 214), "+ RED   - BLACK   RBD-1073", fill=(85, 45, 45), font=get_font(24, True))
    d.text((48, 252), "DO NOT PUNCTURE OR SHORT", fill=(78, 82, 88), font=get_font(20, False))
    img.save(os.path.join(OUT_DIR, "lipo_label.png"))


def make_cap_sleeve_tex():
    img = Image.new("RGB", (512, 512), (16, 28, 52))
    d = ImageDraw.Draw(img)
    # Bright silver negative polarity stripe
    d.rectangle([0, 360, 512, 445], fill=(208, 214, 222))
    for x in range(28, 500, 96):
        d.rectangle([x, 396, x + 44, 408], fill=(26, 36, 56))
    d.text((34, 70),  "1000uF  50V", fill=(215, 220, 228), font=get_font(54, True))
    d.text((34, 146), "105°C  LOW ESR", fill=(180, 190, 206), font=get_font(34, False))
    d.text((34, 220), "1000uF  50V", fill=(215, 220, 228), font=get_font(54, True))
    d.text((34, 294), "RBD-4226  CD110", fill=(170, 182, 198), font=get_font(30, False))
    img.save(os.path.join(OUT_DIR, "cap_sleeve.png"))


def make_pcb_silk_tex(filename, bg_rgb, title, subtitle, pins_top=None, pins_bot=None, traces=True):
    img = Image.new("RGB", (512, 512), bg_rgb)
    d = ImageDraw.Draw(img)
    # Subtle lighter copper traces under solder mask
    if traces:
        tc = tuple(min(255, c + 16) for c in bg_rgb)
        for i in range(6):
            y = 90 + i * 64
            d.line([(24, y), (160, y), (200, y + 24), (488, y + 24)], fill=tc, width=5)
        for i in range(5):
            x = 80 + i * 88
            d.line([(x, 30), (x, 220), (x + 28, 250), (x + 28, 482)], fill=tc, width=4)
    # White silkscreen border
    d.rectangle([14, 14, 498, 498], outline=(235, 240, 244), width=4)
    d.text((32, 195), title, fill=(242, 246, 250), font=get_font(44, True))
    d.text((32, 254), subtitle, fill=(212, 220, 228), font=get_font(28, False))
    if pins_top:
        step = 440 // max(1, len(pins_top))
        for i, lbl in enumerate(pins_top):
            x = 36 + i * step
            d.ellipse([x + 6, 26, x + 28, 48], fill=(212, 172, 62), outline=(240, 210, 110), width=2)
            d.text((x, 54), lbl, fill=(235, 240, 245), font=get_font(18, True))
    if pins_bot:
        step = 440 // max(1, len(pins_bot))
        for i, lbl in enumerate(pins_bot):
            x = 36 + i * step
            d.ellipse([x + 6, 464, x + 28, 486], fill=(212, 172, 62), outline=(240, 210, 110), width=2)
            d.text((x, 434), lbl, fill=(235, 240, 245), font=get_font(18, True))
    img.save(os.path.join(OUT_DIR, filename))


def main():
    make_esp32_rf_tex()
    make_lipo_label_tex()
    make_cap_sleeve_tex()
    make_pcb_silk_tex("pcb_mpu6050.png", (18, 56, 134), "GY-521", "MPU-6050  6DOF",
                      pins_bot=["VCC", "GND", "SCL", "SDA", "XDA", "XCL", "AD0", "INT"])
    make_pcb_silk_tex("pcb_drv8833.png", (134, 22, 28), "DRV8833", "2CH MOTOR  1.5A",
                      pins_top=["AIN1", "AIN2", "EEP", "VM", "GND", "VCC"],
                      pins_bot=["AOT1", "AOT2", "BOT2", "BOT1", "BIN2", "BIN1"])
    make_pcb_silk_tex("pcb_mp1584.png", (18, 92, 46), "MP1584EN", "DC-DC 5.00V BUCK",
                      pins_top=["IN+", "IN-"], pins_bot=["OUT+", "OUT-"])
    make_pcb_silk_tex("pcb_max98357.png", (62, 24, 108), "MAX98357A", "I2S 3W CLASS-D",
                      pins_bot=["LRC", "BCLK", "DIN", "GAIN", "SD", "GND", "VIN"])
    make_pcb_silk_tex("pcb_charger.png", (18, 96, 48), "2S 8.4V 2A", "TYPE-C CHARGER",
                      pins_top=["B+", "BM", "B-"], pins_bot=["USB-C 5V IN"])
    make_pcb_silk_tex("pcb_bms.png", (20, 62, 142), "2S 5A BMS", "7.4V PROTECT",
                      pins_top=["B+", "BM", "B-"], pins_bot=["P+", "P-"])
    make_pcb_silk_tex("pcb_tft.png", (20, 56, 128), "1.69\" IPS", "ST7789V 240x280",
                      pins_bot=["GND", "VCC", "SCL", "SDA", "RES", "DC", "CS", "BLK"])
    # Exact 44-pin (2x22) ESP32-S3-CAM N16R8 top silkscreen
    # Note: In Blender top-view UV (u=X_left->right, v=Y_front->rear, PIL y=0 is top of image = v=1 = rear +Y!)
    # So draw USB-C UART/OTG at TOP (small PIL y) and 3V3/ANTENNA at BOTTOM (large PIL y) so text reads upright from front!
    img = Image.new("RGB", (512, 1024), (16, 18, 22))
    d = ImageDraw.Draw(img)
    d.rectangle([8, 8, 504, 1016], outline=(210, 216, 224), width=3)
    left_pins = ["3V3","3V3","RST","4","5","6","7","15","16","17","18","8","3","46","9","10","11","12","13","14","5V","GND"]
    right_pins = ["GND","43","44","1","2","42","41","40","39","38","37","36","35","0","45","48","47","21","20","19","GND","GND"]
    used = {"3V3","RST","3","46","14","5V","GND","1","2","42","41","40","39","38","0","45","48","47","21","20","19"}
    fnt = get_font(20, True)
    for i in range(22):
        # i=0 is Front (-Y -> PIL bottom y=968), i=21 is Rear (+Y -> PIL top y=44)
        y = 968 - i * 44
        d.ellipse([16, y, 36, y + 20], fill=(215, 175, 62))
        col_l = (0, 220, 245) if left_pins[i] in used else (165, 172, 182)
        d.text((44, y), left_pins[i], fill=col_l, font=fnt)
        d.ellipse([476, y, 496, y + 20], fill=(215, 175, 62))
        col_r = (0, 220, 245) if right_pins[i] in used else (165, 172, 182)
        d.text((426, y), right_pins[i], fill=col_r, font=fnt)
    d.text((134, 340), "ESP32-S3-CAM", fill=(225, 230, 238), font=get_font(34, True))
    d.text((168, 386), "N16R8 · RBD-2789", fill=(160, 170, 184), font=get_font(22, False))
    d.text((114, 18),  "UART          OTG", fill=(225, 230, 238), font=get_font(26, True))
    img.save(os.path.join(OUT_DIR, "pcb_esp32_top.png"))
    print("Generated 11 crisp hardware textures in", OUT_DIR)


if __name__ == "__main__":
    main()
