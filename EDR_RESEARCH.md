# NVIDIA EDR investigation

This is a separate development probe, not a MonitorMage feature or part of its
beta package. The app remains on its existing transform paths.

## Result so far (2026-11-11)

- NVAPI reports driver 621.14, branch r621_02.
- Current Windows output: cloned Samsung/LG, SDR.
- `NvAPI_Disp_HdrColorControl` and its GET operation are available.
- EDR mode 3 SET returns NVAPI_OK using both ABI v2 and ABI v1. The v1 test also
  supplies conventional mastering metadata.
- Immediate and delayed mode GET returns 0 (Off).
- Hidden scRGB FP16 pattern creation, color-space support and Present validated successfully.
- Original NVIDIA state and gamma ramp were confirmed restored by the parent
  and independent recovery helper.

A successful SET is **not proof of working EDR**. The tests above did not present
an HDR application. Readback might reflect SDR output, or the request might be
ignored. Do not call the mode removed or working based on these results.

## Next visual experiment

Run from the project root after closing other color-transform tools or turning
their processing off. Choose the actual GDI output name from the read-only probe.
The user's visual comparisons will happen later, initially with the LG alone.

```powershell
.\build-native\MonitorMageEdrProbe.exe --report '\\.\DISPLAY1'
.\build-native\MonitorMageEdrProbe.exe --validate-pattern '\\.\DISPLAY1'
.\build-native\MonitorMageEdrProbe.exe --pattern '\\.\DISPLAY1' 6
```

The pattern is FP16 linear scRGB, explicitly presented as G10/P709, with white
patches from 10 to 2560 nits and red/green/blue rows. It shows the original mode
for three seconds, requests EDR for six seconds, then restores the original mode
for three seconds. Look for highlight patches becoming distinguishable rather
than all clipping together. Compare grays and colors too. It does not enable
Windows HDR, change EDID, or prove what happens in exclusive fullscreen.

The hidden validation checks texture creation, color-space support and Present;
it does not prove physical output or EDR processing. If needed, follow with
exclusive-fullscreen and true HDR-game tests. Test LG-only SDR/HDR and cloned
SDR separately; record the configuration for every result.

The helper is started before SET, holds an exact snapshot of the NVIDIA HDR
structure and GDI gamma ramp, and restores on completion, timeout or parent death.
It checks the display ID before restoring the gamma ramp. Logs are under reports.

## Visual result and fullscreen preparation (2026-11-18)

LG alone, Windows HDR off, driver 621.14: the user observed no change during
the windowed scRGB test. SET returned NVAPI_OK, but immediate and delayed GET
both remained mode 0. Original NVIDIA state and gamma were verified restored.
This establishes no visible effect in that configuration, not universal removal.

The next experiment is prepared but must **wait for the user's explicit ready**:

```powershell
.\build-native\MonitorMageEdrProbe.exe --validate-fullscreen-pattern '\\.\DISPLAY1'
# Run only after the user says ready:
.\build-native\MonitorMageEdrProbe.exe --fullscreen '\\.\DISPLAY1' 6
```

Validation creates hidden full-resolution resources only; it never calls
SetFullscreenState or requests EDR. Live testing explicitly enters fullscreen,
checks the target and GetFullscreenState, resizes flip-model buffers, then runs
the same three/six/three-second comparison. Escape or losing fullscreen aborts
the comparison. Normal exit verifies windowed state and restores NVIDIA state
again after leaving fullscreen, plus the saved gamma. Exception cleanup leaves
fullscreen; the independent helper restores the saved NVIDIA state and gamma.
No alternate resolution/refresh is requested. Windows fullscreen optimizations
can still affect the actual presentation path; API state is not PresentMon proof.

Hidden resource validation passed on the LG at 3840x2160, 60 Hz, SDR.

## Fullscreen result (2026-11-18)

On the LG alone in SDR with driver 621.14, DXGI confirmed fullscreen on the
intended output. EDR SET returned NVAPI_OK, while immediate and delayed GET
both reported mode 0. The user saw no change in the white patches. The probe
confirmed return to windowed mode and verified restoration of the original
NVIDIA state and gamma ramp. See the local log
`reports/edr-fullscreen-20261118-190833.txt`.

The windowed and DXGI fullscreen tests found no visible EDR effect on this
setup. These results are specific to the tested driver and presentation paths.

## References

- https://docs.nvidia.com/nvapi/group__oglapi.html
- https://docs.nvidia.com/nvapi/struct__NV__HDR__COLOR__DATA__V2.html
- https://github.com/NVIDIA/nvapi/blob/main/nvapi_interface.h
- https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-setfullscreenstate

The probe declares only the documented ABI fields and resolves interfaces at
runtime. It bundles no NVIDIA headers, libraries or driver binaries.
