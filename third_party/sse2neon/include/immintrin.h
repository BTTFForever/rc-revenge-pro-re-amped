// ARM builds only: the Intel header of this name, given by sse2neon (../VENDORED.md).
#pragma once
#include "sse2neon.h"

// The clock counter: ARM's runs at its own fixed rate, not the processor's. Used for timing only.
#define __rdtsc _rdtsc
