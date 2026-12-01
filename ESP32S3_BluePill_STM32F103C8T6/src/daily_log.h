#pragma once
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
void daily_log_path(char *out,size_t size,int64_t epoch_ms,const char *unsynced);
FILE *daily_log_open(const char *path,const char *header);

int daily_log_day(int64_t epoch_ms);
