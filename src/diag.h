#pragma once
// A test copy reports each start-up step and how it is doing.
#ifdef DIAG
void memoryLine();
#define STEP(name) (logLine("step: %s", name), memoryLine())
#else
#define STEP(name)
#endif
