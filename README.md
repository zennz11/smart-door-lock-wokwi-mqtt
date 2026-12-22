<div align="center">

# 🔐 Smart Door Lock

### Simulasi kunci pintu pintar berbasis ESP32, Wokwi, MQTT, dan Node-RED

![ESP32](https://img.shields.io/badge/ESP32-Wokwi-blue)
![MQTT](https://img.shields.io/badge/MQTT-HiveMQ-orange)
![Node-RED](https://img.shields.io/badge/Dashboard-Node--RED-red)

</div>

Project ini mensimulasikan sistem kunci pintu yang dapat dibuka menggunakan keypad maupun dashboard Node-RED. Servo berperan sebagai pengunci pintu, LCD menampilkan status sistem, sensor PIR mendeteksi gerakan, dan buzzer memberikan peringatan ketika terjadi percobaan akses yang mencurigakan.

> **Catatan:** Seluruh rangkaian dijalankan sebagai simulasi di Wokwi, bukan menggunakan perangkat keras asli.

## Fitur utama

| Fitur | Keterangan |
|---|---|
| PIN keypad | Pintu dibuka dengan PIN lalu tombol `#` |
| Kunci manual | Tombol `*` digunakan untuk mengunci pintu |
| Servo lock | Sudut `0°` terkunci dan `90°` terbuka |
| Mode armed | Gerakan PIR saat mode keamanan aktif memicu alarm |
| Perlindungan PIN | Tiga kali PIN salah akan mengaktifkan alarm |
| Dashboard | Kontrol pintu, mode armed, validasi PIN, ganti PIN, dan log akses |
| LCD 16×2 | Menampilkan status pintu, mode keamanan, koneksi MQTT, dan input PIN |

PIN bawaan untuk keperluan demo adalah `1234`. PIN dapat diganti melalui dashboard dengan panjang 4–8 digit angka.

## Komponen simulasi

- ESP32 DevKit V4
- Keypad membrane 4×4
- LCD 16×2 I2C
- Servo
- Sensor gerak PIR
- Buzzer

### Sambungan pin

| Komponen | Pin ESP32 |
|---|---|
| Servo | GPIO 18 |
| PIR | GPIO 19 |
| Buzzer | GPIO 23 |
| LCD SDA | GPIO 21 |
| LCD SCL | GPIO 22 |
| Baris keypad | GPIO 13, 14, 27, 26 |
| Kolom keypad | GPIO 25, 33, 32, 4 |

## Cara menjalankan

1. Buat project ESP32 baru di Wokwi.
2. Salin isi `sketch.ino` ke editor kode.
3. Salin isi `diagram.json` ke tab diagram.
4. Tambahkan library yang tercantum pada `libraries.txt`.
5. Jalankan simulasi dan tunggu ESP32 terhubung ke Wi-Fi `Wokwi-GUEST`.
6. Import `node-red-flow.json` ke Node-RED.
7. Pastikan package `node-red-dashboard` sudah terpasang, lalu klik **Deploy**.
8. Buka dashboard Node-RED untuk mengontrol dan memantau pintu.

Broker yang digunakan adalah broker publik HiveMQ pada `broker.hivemq.com:1883`.

## Topik MQTT

| Topik | Arah | Fungsi |
|---|---|---|
| `smartdoor/zennz11/pintu/status` | ESP32 → dashboard | Status kunci, armed, alarm, gerakan, dan event terakhir |
| `smartdoor/zennz11/pintu/log` | ESP32 → dashboard | Catatan aktivitas akses |
| `smartdoor/zennz11/pintu/cmd/lock` | Dashboard → ESP32 | Perintah `LOCK` atau `UNLOCK` |
| `smartdoor/zennz11/pintu/cmd/armed` | Dashboard → ESP32 | Mengaktifkan atau menonaktifkan mode keamanan |
| `smartdoor/zennz11/pintu/cmd/verify` | Dashboard → ESP32 | Memvalidasi PIN dari dashboard |
| `smartdoor/zennz11/pintu/cmd/pin` | Dashboard → ESP32 | Mengganti PIN |
| `smartdoor/zennz11/pintu/cmd/alarm_reset` | Dashboard → ESP32 | Mematikan alarm |

Contoh payload status:

```json
{
  "lock": "LOCKED",
  "armed": true,
  "alarm": false,
  "motion": false,
  "event": "Mode keamanan diaktifkan"
}
```

## Skenario pengujian

- Masukkan PIN yang benar, lalu pastikan servo bergerak ke posisi terbuka.
- Tekan `*` untuk mengunci kembali.
- Masukkan PIN salah sebanyak tiga kali dan amati alarm buzzer.
- Aktifkan mode **Armed**, kemudian picu sensor PIR.
- Gunakan dashboard untuk membuka, mengunci, mengganti PIN, dan mematikan alarm.

## Batasan

Broker MQTT publik hanya cocok untuk pembelajaran dan simulasi. Untuk pintu sungguhan, gunakan broker pribadi, autentikasi, koneksi TLS, serta penyimpanan PIN yang aman.
