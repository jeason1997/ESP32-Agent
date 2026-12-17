#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

bool script_cancelled(void);
#define SCRIPT_MAX 8192
#define AXIS_MAX 1024
typedef void (*frame_sink)(char kind,const void *data,int n);
bool lua_display(const char *source,int width,int height,void *arena,size_t bytes,
                 frame_sink send,char *report,size_t cap);
#include <time.h>
bool device_time(struct tm *now);
bool device_temperature(float *c);
