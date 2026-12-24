#pragma once
#define M_PI 3.14159265358979323846
double sin(double);
double cos(double);
double exp(double);
double log(double);
double atan(double);
double acos(double);
double pow(double, double);
double ldexp(double, int);
double frexp(double, int *);
#define sqrt __builtin_sqrt
#define floor __builtin_floor
#define ceil __builtin_ceil
#define rint __builtin_rint
#define fabs __builtin_fabs
#define fabsf __builtin_fabsf
