#ifndef XLANG_FOREIGN_FIXTURE_H
#define XLANG_FOREIGN_FIXTURE_H

#include <stdint.h>

typedef struct measurement {
	uint8_t tag;
	double number;
	int16_t change;
	uint8_t valid;
} measurement;

struct pair { int16_t left; float right; };

struct nested_measurement {
	uint8_t tag;
	measurement sample;
	struct pair pair;
	struct pair second;
};

measurement update_measurement(measurement value, int32_t delta);
struct nested_measurement update_nested(struct nested_measurement value);
const char *echo_text(const char *text);
int8_t narrow(void);
void *new_opaque(int32_t value);
int32_t read_opaque(const void *value);
void free_opaque(void *value);
typedef int8_t (*small_callback)(int16_t, void *, const char *);
int8_t invoke_small(small_callback callback);

#pragma pack(push, 1)
struct packed_record { uint8_t tag; double number; };
#pragma pack(pop)
struct packed_record unsupported_packing(struct packed_record value);
double sum_variadic(int32_t count, ...);

#endif
