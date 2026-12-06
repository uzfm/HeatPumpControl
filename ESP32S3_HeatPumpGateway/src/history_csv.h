#pragma once
#include <stdint.h>
#include <stdbool.h>
#define HC_CHANNELS 15
#define HC_POINTS 360
typedef struct {double sum[HC_CHANNELS];uint32_t counts[HC_CHANNELS],count;} hc_point_t;
typedef struct {uint32_t scanned,accepted,invalid,other,indexed;int64_t first_epoch,last_epoch;bool partial;bool (*progress)(void *);void *context;} hc_stats_t;
/* CSV is authoritative. The append-only minute index is disposable and rebuilds
   on a corrupt checksum, truncated source or interrupted cache update. */
bool hc_collect(const char *csv,const char *index,int64_t from,int64_t to,hc_point_t *points,hc_stats_t *stats);
