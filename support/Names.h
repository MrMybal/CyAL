#pragma once
// Included before everything else. The headers of CyDSP call sin, cos and exp: here, these calls
// reach the functions of CyAL (see Elementary.h), the same during live editing and in an export.
// Under their usual names, LLVM would also compute them early with the library of the machine that
// compiles, and the last bits would depend on it.
extern "C" {
double sin(double) __asm__("cyal_sin");
double cos(double) __asm__("cyal_cos");
double exp(double) __asm__("cyal_exp");
double pow(double, double) __asm__("cyal_pow_is_not_provided");
}
