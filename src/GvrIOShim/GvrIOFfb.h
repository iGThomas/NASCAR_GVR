// GvrIOFfb - collision jolts at cabinet strength, and a log of the arcade's force feedback
// (see GvrIOFfb.cpp).
#pragma once

// Race, log on: call with every GvrIO message, before ffb_filter.
void ffb_trace(const int* msg);

// Race: call with every GvrIO message before the OEM. `send` delivers a message to the OEM.
// True = handled here, do not forward.
typedef void* (*FfbSend)(int* msg);
bool ffb_filter(const int* msg, FfbSend send);
