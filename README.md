# PJP Screen Capture (FFGL untuk Resolume)

Source plugin FFGL yang menangkap layar secara live memakai DXGI Desktop Duplication.

## Build lewat GitHub
1. Buat repo baru di github.com, upload semua isi folder ini (termasuk folder `.github`).
2. Buka tab **Actions**, tunggu workflow "Build FFGL plugin" selesai (hijau).
3. Klik run tersebut, download artifact **PJP-ScreenCapture-FFGL** (isinya `PJPScreenCapture.dll`).

## Pasang
Copy DLL ke `Documents\Resolume Arena\Extra Effects`, restart Resolume.
Plugin ada di tab **Sources** dengan nama **PJP Screen Capture**.

## Parameter
- Monitor: 0 = Monitor 1, 0.25 = Monitor 2, 0.5 = Monitor 3, 0.75 = Monitor 4
- X, Y, Lebar, Tinggi: crop area yang ditampilkan (0 sampai 1)

## Rilis versi
`git tag v1.0 && git push origin v1.0` — DLL otomatis terlampir di halaman **Releases**.
