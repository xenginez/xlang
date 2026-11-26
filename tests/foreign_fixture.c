#include <stdint.h>
#include <stdlib.h>
#include <stdarg.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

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

EXPORT int32_t edit_bytes(uint8_t *first, uint8_t *second, int32_t count)
{
	if (count == 0)
		return first == 0 && second == 0;
	if (count != 2 || first[0] != 0 || first[1] != 255)
		return -1;
	first[0] = 42;
	second[1] = 0;
	return first == second;
}

struct measurement
{
	uint8_t tag;
	double number;
	int16_t change;
	uint8_t valid;
};

EXPORT struct measurement update_measurement(struct measurement item, int32_t increment)
{
	item.valid = item.valid && item.tag == 17 && item.change == -5;
	item.tag = 42;
	item.number += increment;
	item.change *= 2;
	return item;
}

struct pair
{
	int16_t left;
	float right;
};

struct nested_measurement
{
	uint8_t tag;
	struct measurement sample;
	struct pair pair;
	struct pair second;
};

EXPORT struct nested_measurement update_nested(struct nested_measurement item)
{
	item.sample = update_measurement(item.sample, item.tag);
	struct pair previous = item.pair;
	item.pair = item.second;
	item.second = previous;
	item.tag = 99;
	return item;
}

EXPORT void *new_opaque(int32_t value)
{
	int32_t *storage = malloc(sizeof(*storage));
	if (storage != NULL)
		*storage = value;
	return storage;
}

EXPORT int32_t read_opaque(const void *value)
{
	return value == NULL ? -1 : *(const int32_t *)value;
}

EXPORT void free_opaque(void *value)
{
	free(value);
}

struct pointer_box { void *value; uint8_t tag; };

EXPORT struct pointer_box echo_pointer_box(struct pointer_box input)
{
	input.tag++;
	return input;
}

EXPORT double sum_variadic(int32_t count, ...)
{
	va_list arguments;
	va_start(arguments, count);
	double total = 0;
	if (count > 0) total += va_arg(arguments, int);
	if (count > 1) total += va_arg(arguments, double);
	if (count > 2) total += va_arg(arguments, uint32_t);
	if (count > 3) total += read_opaque(va_arg(arguments, void *));
	if (count > 4) total += va_arg(arguments, int);
	va_end(arguments);
	return total;
}

EXPORT int8_t invoke_small(int8_t (*callback)(int16_t, void *, const char *))
{
	int32_t stored = 23;
	return callback(-9, &stored, "native");
}

EXPORT struct nested_measurement invoke_nested(struct nested_measurement input,
	struct nested_measurement (*callback)(struct nested_measurement))
{
	return callback(input);
}

EXPORT int32_t invoke_then_write(int32_t (*callback)(int32_t), uint8_t *data)
{
	int32_t first = callback(17);
	int32_t second = callback(1);
	data[0] = (first == 0 && second == 0) ? 42 : 99;
	return first + second;
}

static int32_t (*retained)(int32_t);

EXPORT void store_callback(int32_t (*callback)(int32_t)) { retained = callback; }
EXPORT int32_t invoke_stored(int32_t input) { return retained ? retained(input) : -1; }

struct notification { void (*callback)(int32_t, const char *); int32_t value; };

#ifdef _WIN32
static DWORD WINAPI notify_thread(void *opaque)
#else
static void *notify_thread(void *opaque)
#endif
{
	struct notification *event = opaque;
	char message[] = "copied";
	event->callback(event->value, message);
	message[0] = 'X';
	return 0;
}

EXPORT int32_t notify_on_thread(void (*callback)(int32_t, const char *), int32_t value)
{
	struct notification event = { callback, value };
#ifdef _WIN32
	HANDLE thread = CreateThread(NULL, 0, notify_thread, &event, 0, NULL);
	if (!thread) return -1;
	const int32_t result = WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0 ? 0 : -2;
	CloseHandle(thread);
	return result;
#else
	pthread_t thread;
	if (pthread_create(&thread, NULL, notify_thread, &event) != 0) return -1;
	return pthread_join(thread, NULL) == 0 ? 0 : -2;
#endif
}

typedef int32_t (*result_callback)(int32_t, const void *);

struct callback_job
{
	result_callback callback;
	int32_t argument, result;
#ifdef _WIN32
	HANDLE thread;
#else
	pthread_t thread;
#endif
};

#ifdef _WIN32
static DWORD WINAPI result_thread(void *opaque)
#else
static void *result_thread(void *opaque)
#endif
{
	struct callback_job *job = opaque;
	const int32_t borrowed = job->argument + 1;
	job->result = job->callback(job->argument, &borrowed);
	return 0;
}

EXPORT void *start_result_on_thread(result_callback callback, int32_t value)
{
	struct callback_job *job = malloc(sizeof(*job));
	if (!job) return NULL;
	job->callback = callback;
	job->argument = value;
#ifdef _WIN32
	job->thread = CreateThread(NULL, 0, result_thread, job, 0, NULL);
	if (job->thread) return job;
#else
	if (pthread_create(&job->thread, NULL, result_thread, job) == 0) return job;
#endif
	free(job);
	return NULL;
}

EXPORT int32_t finish_result_on_thread(void *opaque)
{
	struct callback_job *job = opaque;
	if (!job) return -1;
#ifdef _WIN32
	if (WaitForSingleObject(job->thread, INFINITE) != WAIT_OBJECT_0) return -2;
	CloseHandle(job->thread);
#else
	if (pthread_join(job->thread, NULL) != 0) return -2;
#endif
	const int32_t result = job->result;
	free(job);
	return result;
}

EXPORT int32_t call_result_on_thread(result_callback callback, int32_t value)
{
	return finish_result_on_thread(start_result_on_thread(callback, value));
}
