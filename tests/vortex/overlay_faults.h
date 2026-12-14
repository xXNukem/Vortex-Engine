#pragma once

// Enabled only in the native test executable linked to a shared SDL library.
// The selected SDL entry point rejects one call; every other call uses SDL.
namespace overlay_faults {
enum class Boundary { pipelineAfterSampler, map, copy, render, submit, showWindow };
void arm(Boundary boundary,unsigned skip=0);
bool consumed();
// Native test only. Dimensions of the last successfully allocated SDL GPU texture.
unsigned long long texturePixels();
}
