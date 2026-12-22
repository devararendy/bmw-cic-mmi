# Kamera otomatis saat gigi R (catatan rancangan)

Status 2026-12-22: **ditunda, belum ada kode.** Dikerjakan setelah kamera manual (tombol IP Camera) terbukti tampil di CIC.

## Keputusan

- Pemicu utama: gambar PDC yang dibuka CIC sendiri. Di mobil uji (E84 matic) gambar itu muncul otomatis saat masuk R.
- EGS hanya konfirmasi tambahan, kalau terbukti bisa dibaca dari dalam CIC.
- Kondisi awal mati; aktif lewat satu file pengaturan di stick (nama belum ditentukan).

## Alur

1. Sesi kamera disiapkan di latar belakang, sehingga stream sudah berjalan sebelum masuk R.
2. Gambar PDC terbuka: video kamera ditampilkan menggantikannya.
3. Gambar PDC tertutup: video ditutup, layar kembali ke halaman sebelumnya.
4. Kamera belum siap, putus, atau berhenti: gambar PDC bawaan tetap tampil. Jangan pernah menyisakan gambar beku.

## Titik masuk di kode

`cpl/src/plugin/cpl_hmi.cpp`: `cam_app()` (aplikasi aktif 11..13 = parkir/PDC/kamera), `cam_view_mem()`, `cam_view()`, `cam_tick()`,
tabel `kCamBuilds`. Sekarang `cam_tick()` menyerahkan layar ke PDC; untuk sesi kamera urutannya harus dibalik. Untuk CarPlay
perilakunya tidak boleh berubah.

## Posisi tuas dari EGS (diukur lewat D-CAN, kontak ON, mesin mati)

SGBD `GS1912`, job `STATUS_PRND`, alamat `0x18`. Request `22 19 4F`, jawaban `62 19 4F xx`; sekitar 50 ms per baca.

| xx   | Posisi                                                              |
| ---- | ------------------------------------------------------------------- |
| `01` | P                                                                   |
| `02` | R                                                                   |
| `04` | N                                                                   |
| `06` | D                                                                   |
| `00` | sedang berpindah (terlihat sampai sekitar 0,5 detik): diabaikan     |

P ke D selalu melewati R: tahan sekitar 0,3-0,5 detik sebelum menganggapnya mundur.

Dari dalam CIC, lewat layanan MOIP `127.0.0.1:10200` (lihat `docs/develop/moip-api.md` di cic-plugin-framework), EGS **belum
terbukti** menjawab: di E90 tester F4 tidak mendapat jawaban, F7 belum dicoba ke EGS.

Cadangan: `CPos_Position` di `cpl_hmi.cpp` memberi kecepatan negatif saat mundur, tetapi baru setelah mobil bergerak.

## Belum terjawab

- Apakah video kita bisa tampil di atas gambar PDC (hanya bisa dibuktikan di CIC).
- Apakah build HmiMain mobil uji ada di `kCamBuilds` (perlu `CICINFO.TXT`).
- PDC juga bisa dibuka lewat tombolnya, tanpa gigi R.
- Bunyi PDC harus tetap terdengar selama kamera tampil.
- Kode sudah bisa dikompilasi dengan `cpl/tools/build_gcc14.sh`, tetapi hasilnya belum pernah dijalankan di CIC.
