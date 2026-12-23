# HDR input on an SDR panel

The experimental HDR to SDR correction targets an SDR panel that accepts full-range
RGB with HDR10 signalling and displays the numbers as ordinary SDR. It cannot
make a game offer HDR. It would produce the wrong brightness on a TV that
actually interprets the signal as HDR.

## Live correction

1. Select the SDR panel in a single-display or extended desktop setup.
2. Choose Corrections > HDR to SDR and match the monitor's picture mode.
3. Enable the correction with Windows HDR on. Disable it before changing
   the monitor to a mode that handles HDR itself.

The sRGB setting uses the matrix and curve from the Samsung B test.
Display P3 uses D65 P3 primaries and the sRGB transfer curve. Adobe RGB
uses its own primaries and a 563/256 power law. MonitorMage uses Windows
SDR white as the reference and maps each PQ channel after creative curves.
All three targets use 4,096 entries per channel. The correction stays out
of portable looks and screenshots. The existing profile recovery helper
handles exit and loss of the editor. An existing HDR profile blocks activation unless the current user has
one of the two verified Samsung Profile B files on a recognized Virtual HDR
connection. The check uses the complete ICC file's SHA-256 digest. The
temporary profile replaces the active transform and uses sRGB as its base.
The guardian restores the previous selection and leaves the original file
installed. To check recognition without activating a profile, run
`MonitorMageMhcTests.exe --check-virtual-hdr <display-name>` with the
Windows source name from the diagnostic report.

## Prepare two profiles for offline inspection

1. Build the project with `build.cmd`.
2. Locate an RGB display profile with XYZ primaries and no MHC2 tag.
3. Use a new output directory. For a synthetic sRGB example in PowerShell, run

   ```powershell
   $base = "$env:windir\System32\spool\drivers\color\sRGB Color Space Profile.icm"
   .\build-native\MonitorMageGamutProbe.exe --prepare-hdr-to-sdr $base reports\trial 203 0.01 1000 400 srgb
   ```

   The four numbers are source paper white, minimum, peak and full-frame
   luminance in nits. These are example inputs, not panel measurements.
   The last parameter selects the panel primaries, either `srgb` or `p3`
   for Display P3. Both examples assume an sRGB transfer curve.
4. Inspect the printed neutral patch values and the two files. The tool opens
   each profile through Windows without installing or associating it.
   Keep the profiles offline. Do not assign them to a live display by hand.

## What the two files test

* `SDR-Curves.icc` keeps the identity matrix and converts PQ to SDR with
  4,096 samples per channel. It tests brightness alone.
* `SDR-Panel.icc` adds a primary adjustment. With column vectors the matrix
  is RGB-to-XYZ(BT.2020) times XYZ-to-RGB(panel). Windows supplies the final
  conversion to BT.2020. In combination the panel receives its own RGB values.

The [Windows calibration pipeline](https://learn.microsoft.com/en-us/windows/win32/wcs/display-calibration-mhc)
places the programmable matrix before signal encoding and the user curves
after it. Whether a particular driver honors both adjustments in a game
still requires testing. A successful file read proves only that Windows
can open the profile.

## Limits and next hardware test

The screenshot path maps luminance and compresses out-of-range colors toward
neutral. Hardware curves operate independently on red, green and blue.
Bright saturated colors can change hue and out-of-gamut colors can clip.
The screen test must compare colors as well as a gray ramp.

Before any live test, use a timed recovery helper, snapshot the active
display identity, profile, scope and gamma ramp, and confirm a second display
is available for recovery. Use the actual source white and metadata.
Test a neutral profile first. Then compare curves alone with the compensated
profile. Check 500, 700, 1,000 and 2,000 nit patches, dark grays, primaries,
and return to the original state after timeout. A screenshot taken before
the output adjustment cannot verify what the physical panel shows.
