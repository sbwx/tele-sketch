#pragma once

// Keeps the canvas across a reset. Pixels, not the stroke log, because
// anything baked into the baseline is no longer in the log to replay.
bool saveCanvas();
bool loadCanvas();
