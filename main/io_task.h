#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef struct {
    atomic_bool cancel,paused,parked;
    atomic_uint pins,lua_bytes,lua_peak;
    uint32_t id;
    bool diagnostic;
} io_control;
bool run_io(const char *code,char *out,size_t cap,io_control *control);
bool check_io(const char *code,char *out,size_t cap);
bool init_io(void);
int stop_waves(void);
