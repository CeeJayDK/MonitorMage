#pragma once

namespace screenshot
{
// On demand only. Playback is asynchronous and never delays PNG processing.
void PlayCaptureSound() noexcept;
}
