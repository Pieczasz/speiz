#ifndef FROMAGE_H
#define FROMAGE_H

#include <stddef.h>
#include <stdint.h>

typedef struct fromage fromage_t;

typedef struct {
  const char *key;
  const char *value;
} fromage_label_t;

typedef struct {
  const fromage_label_t *labels;
  size_t label_count;
  int64_t timestamp_ms;
  double value;
} fromage_sample_t;

typedef void (*fromage_sample_cb)(int64_t timestamp_ms, double value, void *user_data);

fromage_t *fromage_open(const char *path);
void fromage_close(fromage_t *db);

int fromage_insert(fromage_t *db, const fromage_sample_t *sample);
int fromage_query_range(fromage_t *db, const fromage_label_t *labels, size_t label_count,
                        int64_t start_ms, int64_t end_ms, fromage_sample_cb callback,
                        void *user_data);

#endif
