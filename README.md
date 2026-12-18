# PJP Screen Capture v1.1 (FFGL untuk Resolume)

Source plugin FFGL: tangkap layar live (DXGI Desktop Duplication).

## Build lewat GitHub
1. Upload semua isi folder ini ke repo GitHub (termasuk folder `.github`).
2. Tab **Actions**, tunggu "Build FFGL plugin" selesai. Langkah terakhir "Cek export plugMain" harus hijau.
3. Download artifact **PJP-ScreenCapture-FFGL** (`PJPScreenCapture.dll`).

## Pasang
Hapus DLL versi lama dari `Documents\Resolume Arena\Extra Effects`, copy DLL baru, restart Resolume.

## Kalau masih crash
Kirim isi file log: ketik `%TEMP%` di Explorer, buka `PJP_ScreenCapture_log.txt`.
Juga: Event Viewer > Windows Logs > Application > "Application Error" terbaru (lihat Faulting module name).
