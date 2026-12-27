#pragma once
// For a function called at each level of a recursion that does not recurse itself: copied into
// its caller, its variables would take room on the stack at every level.
#ifdef _MSC_VER
#define CYAL_APART __declspec(noinline)
#else
#define CYAL_APART __attribute__((noinline))
#endif
