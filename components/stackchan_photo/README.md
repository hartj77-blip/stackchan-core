# stackchan_photo

The camera, the microSD card and the photo booth (`photo::init`). Opt-in:
Server Bot excludes it in its top-level CMakeLists
(`set(EXCLUDE_COMPONENTS stackchan_photo)`) to keep its RAM.

A tier that uses it needs these in its `sdkconfig.defaults.cores3`:

```
# --- GC0308 camera (photo booth) ---
# Frames in PSRAM, DMA ping-pong buffer in internal RAM. The driver's
# DMA-straight-into-PSRAM mode garbles every RGB565 frame, so it stays off.
# 16 KB max gives 6-line VGA halves = 15 KB, only while the camera is on.
CONFIG_CAMERA_PSRAM_DMA=n
CONFIG_CAMERA_DMA_BUFFER_SIZE_MAX=16384
# Only the CoreS3's sensor: the others' register tables sit in internal .data.
CONFIG_OV7670_SUPPORT=n
CONFIG_OV7725_SUPPORT=n
CONFIG_NT99141_SUPPORT=n
CONFIG_OV2640_SUPPORT=n
CONFIG_OV3660_SUPPORT=n
CONFIG_OV3640_SUPPORT=n
CONFIG_OV5640_SUPPORT=n
CONFIG_GC2145_SUPPORT=n
CONFIG_GC032A_SUPPORT=n
CONFIG_GC0308_SUPPORT=y
CONFIG_BF3005_SUPPORT=n
CONFIG_BF20A6_SUPPORT=n
CONFIG_SC101IOT_SUPPORT=n
CONFIG_SC030IOT_SUPPORT=n
CONFIG_SC031GS_SUPPORT=n
CONFIG_HM1055_SUPPORT=n
CONFIG_HM0360_SUPPORT=n
CONFIG_MEGA_CCM_SUPPORT=n

# --- microSD ---
# Long names ("sticker packs", IMG_20260927_101500.jpg), buffers in PSRAM.
CONFIG_FATFS_LFN_HEAP=y
CONFIG_FATFS_MAX_LFN=255
CONFIG_FATFS_ALLOC_PREFER_EXTRAM=y
```

Remote: `/api/<tier>/sd?path=/sd/...` (GET a folder or file, POST a file,
DELETE) and `/api/<tier>/camera.raw` (diagnostics). Sticker packs go in
`/sd/photos/sticker packs/`.
