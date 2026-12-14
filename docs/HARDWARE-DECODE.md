# Hardware video decode

Spool decodes video on the GPU through libmpv and FFmpeg when the machine supports it. This page lists what each GPU vendor needs, how to check that the pieces are in place, and what to do on a machine with more than one GPU. The tables and the Packages by distribution section describe Linux. [Windows](#windows) has its own section.

## Supported decoders

| Hardware | Decoder block | Path in Spool |
| --- | --- | --- |
| NVIDIA | NVDEC | Playback > Hardware Decoder > NVIDIA NVDEC |
| AMD, GCN generations up to Vega | UVD | Playback > Hardware Decoder > VA-API |
| AMD, Raven and newer APUs and RDNA | VCN | Playback > Hardware Decoder > VA-API |
| Intel | Quick Sync | Playback > Hardware Decoder > Intel Quick Sync, or VA-API |

On Windows, the same table reads: NVIDIA through NVDEC or Direct3D 11, AMD (UVD and VCN) and Intel through Direct3D 11, and Intel also through native Quick Sync. See [Windows](#windows).

VDPAU and a copy-back variant of each decoder are also in the menu. Copy-back decodes on the GPU and copies the frames to system memory, which is slower and works across GPUs.

Quick Sync is reachable two ways. Native QSV goes through FFmpeg's libvpl wrapper and needs an FFmpeg built with it. VA-API goes through Intel's iHD driver to the same media engine and needs only the iHD driver. The check accepts either and reports which one works. Run `ffmpeg -hwaccels` to see whether your FFmpeg has `qsv`.

Choosing a specific decoder does not force it. If the GPU or driver cannot decode a file, mpv falls back to software, and Spool shows a warning in the status bar. The status bar's `hwdec:` field shows what is in use.

## Packages by distribution

The installers (`./install.sh`) install the AMD and Intel packages for the GPUs they find. They never install NVIDIA's proprietary driver. When that driver is already loaded, they add its decode library.

### AMD

The VA-API driver for AMD GPUs is part of Mesa. Some distributions strip the H.264, HEVC, and VC-1 decoders out of their Mesa build because of patent licensing, and a second package restores them.

| Distribution | Package |
| --- | --- |
| Fedora | `mesa-va-drivers-freeworld` from RPM Fusion free |
| Debian, Ubuntu | `mesa-va-drivers` (on newer releases the driver is inside `mesa-libgallium`, which Mesa already pulls in) |
| Arch, Manjaro | `mesa` |
| openSUSE | `Mesa-libva`, with Packman's Mesa build for the full codec set |
| NixOS | `hardware.graphics.enable = true;` (nixpkgs builds Mesa with all video codecs) |

### Intel

The iHD driver (`intel-media-driver`) covers Broadwell and newer for VA-API. Native Quick Sync needs the oneVPL dispatcher and the GPU runtime, which cover Tiger Lake and newer.

| Distribution | iHD driver | oneVPL dispatcher and runtime |
| --- | --- | --- |
| Fedora | `intel-media-driver` from RPM Fusion nonfree | `libvpl`, `intel-vpl-gpu-rt` |
| Debian, Ubuntu | `intel-media-va-driver-non-free` (Debian's non-free component and Ubuntu's multiverse) or `intel-media-va-driver` | `libvpl2`, `libmfx-gen1.2` |
| Arch, Manjaro | `intel-media-driver` | `libvpl`, `vpl-gpu-rt` |
| openSUSE | `intel-media-driver` | `libvpl2`, `libmfx-gen1_2` |
| NixOS | `intel-media-driver` | `vpl-gpu-rt` (the `ffmpeg-full` that Spool uses includes libvpl) |

GPUs older than Broadwell use the i965 driver instead: `i965-va-driver` on Debian and Ubuntu, `libva-intel-driver` on Arch, and `intel-vaapi-driver` in nixpkgs. The installers do not install it.

### NVIDIA

NVDEC needs NVIDIA's proprietary user-space driver and its decode library, `libnvcuvid.so.1`. Nouveau cannot do NVDEC. The decode library has to match the loaded driver version.

| Distribution | Driver | Decode library |
| --- | --- | --- |
| Fedora | `akmod-nvidia` from RPM Fusion nonfree, see [rpmfusion.org/Howto/NVIDIA](https://rpmfusion.org/Howto/NVIDIA) | `xorg-x11-drv-nvidia-cuda-libs` |
| Debian | `nvidia-driver` from the non-free component, see [wiki.debian.org/NvidiaGraphicsDrivers](https://wiki.debian.org/NvidiaGraphicsDrivers) | `libnvcuvid1` |
| Ubuntu | `sudo ubuntu-drivers install` | `libnvidia-decode-<branch>`, where the branch matches the driver, for example `libnvidia-decode-580` for `nvidia-driver-580` |
| Arch, Manjaro | `nvidia-open` (Turing and newer) or `nvidia`, see [wiki.archlinux.org/title/NVIDIA](https://wiki.archlinux.org/title/NVIDIA); Manjaro installs drivers with `sudo mhwd -a pci nonfree 0300` | `nvidia-utils` (installed with the driver) |
| openSUSE | NVIDIA's repository, see [en.opensuse.org/SDB:NVIDIA_drivers](https://en.opensuse.org/SDB:NVIDIA_drivers) | `nvidia-video-G0N`, where `G0N` is the driver generation, for example `nvidia-video-G06` |
| NixOS | `services.xserver.videoDrivers = [ "nvidia" ];` (see the NixOS section of [INSTALL.md](INSTALL.md#nixos)) | included in the driver package; Spool's wrapper adds `/run/opengl-driver/lib` to the library path |

The installers print the matching package name when they find a loaded NVIDIA driver without the decode library.

## Checking support

Run `spool --hw-report` in a terminal, or open Help > Hardware Decode Check. Each decoder is tested in layers: the FFmpeg build, the embedded libmpv, the driver libraries, and the GPU hardware.

- **Verified** means every layer passed on this machine. For the GPU layer, that means a CUDA device opened and `libnvcuvid` loaded (NVIDIA), a QSV device opened, or the VA-API driver listed decode profiles for the GPU (AMD and Intel). A decoded frame is not part of the check.
- **Not verified** means the software stack is ready but this machine has no matching GPU to test.
- **Missing** means a required piece is absent. The message names it.

The report decides UVD versus VCN from the codename in the Mesa VA-API driver string, for example `navi23` or `polaris10`. That is an inference from a built-in table of Mesa codenames, and unrecognized codenames are reported without an engine name. To confirm a decoder, play a file with it selected and read `hwdec:` in the status bar.

`vainfo` (package `vainfo` on Debian and Ubuntu, `libva-utils` on Fedora, Arch, and openSUSE, and in nixpkgs) lists the VA-API profiles a GPU offers, independent of Spool. If it prints an error about the driver, install the VA-API driver for your GPU from the tables above. `LIBVA_DRIVER_NAME=radeonsi` (AMD) or `LIBVA_DRIVER_NAME=iHD` (Intel) forces a driver when the automatic choice is wrong.

## Windows

On Windows, the graphics driver from your GPU maker (or the one Windows Update installs) includes the decoder. Nothing else needs installing, and the Spool package carries FFmpeg and libmpv with the matching decode support.

| Menu entry (Playback > Hardware Decoder) | Meaning |
| --- | --- |
| Automatic (safe) | Lets mpv pick a decoder that is safe to use and falls back to software. |
| NVIDIA NVDEC, and its copy-back variant | Decodes on an NVIDIA GPU through `nvcuda.dll` and `nvcuvid.dll`, which come with NVIDIA's driver. |
| Direct3D 11, and its copy-back variant | Decodes through D3D11VA on any GPU whose driver offers it. This is the path for AMD UVD and VCN, and it works on NVIDIA and Intel too. |
| DXVA2, and its copy-back variant | The older Direct3D 9 interface to the same hardware. Use it when Direct3D 11 gives trouble on an old GPU or driver. |
| Intel Quick Sync, and its copy-back variant | Native QSV through FFmpeg. It needs the Intel graphics driver and a GPU that the oneVPL runtime supports. Direct3D 11 reaches the same media engine on older Intel GPUs. |
| Software | No hardware decoding. |

Copy-back variants decode on the GPU and copy the frames to system memory, which is slower and works across GPUs, as on Linux.

### Windows report

`spool.com --hw-report` (or Help > Hardware Decode Check) has three technology sections:

- **NVIDIA NVDEC.** Tests the FFmpeg build, libmpv, `nvcuda.dll`, `nvcuvid.dll`, and opens a CUDA device.
- **Intel Quick Sync Video.** Tests native QSV, and separately the Direct3D 11 path on each Intel GPU. Either one passing gives Verified.
- **AMD UVD and VCN (Direct3D 11).** Tests the Direct3D 11 stack and asks each AMD GPU for its decode profiles through `ID3D11VideoDevice`.

The GPU list comes from DXGI. Software adapters, such as Microsoft's Basic Render Driver, are skipped. Each GPU row lists the codecs its driver offers: H.264, HEVC, VP9, AV1, VP8, MPEG-2, and VC-1 where present. Verified, Not verified, and Missing mean what they mean on Linux. A decoded frame is not part of the check.

Windows does not tell programs whether an AMD GPU decodes with UVD or VCN, so the report does not either. The driver picks the engine. A row says so. To confirm what is in use, play a file with a decoder selected and read `hwdec:` in the status bar.

On a machine with more than one GPU, Windows picks the GPU that renders the window. To decode on the other GPU, choose a copy-back variant, or set the window to the GPU you want in Settings > System > Display > Graphics.

Virtual machines and remote desktop sessions usually lack GPU decode. The report then shows a software adapter or no GPU, and playback falls back to software.

## Machines with more than one GPU

This section describes Linux. See [Windows](#windows-report) for Windows.


Direct NVDEC, VA-API, and QSV output needs the video surface to live on the GPU that decodes. When Spool renders on one GPU and you want another GPU's decoder, choose the copy-back variant, which decodes on the chosen GPU and copies frames to system memory. To pick a specific VA-API device, set `SPOOL_MPV_OPTIONS="vaapi-device=/dev/dri/renderD129"` and look in `/dev/dri/by-path` to see which render node belongs to which GPU.

On Qt older than 6.5, Wayland hardware decoding interop is not enabled, and mpv falls back to copy-back decoding.
