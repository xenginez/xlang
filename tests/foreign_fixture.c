#include <stdint.h>

#if defined(XLANG_STATIC_TEST_FIXTURE)
#define EXPORT
#elif defined(_WIN32)
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

static int32_t recorded;

EXPORT double mix(int32_t a, float b, double c, uint64_t d, int16_t e, uint8_t f)
{
	return a + b + c + (double)(d % 10) + e + f;
}

EXPORT int8_t narrow(void)
{
	return -7;
}

EXPORT void record_value(int32_t n)
{
	recorded = n;
}

EXPORT int32_t read_value(void)
{
	return recorded;
}

EXPORT const char *echo_text(const char *text)
{
	return text;
}
