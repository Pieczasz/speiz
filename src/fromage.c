#include "fromage/fromage.h"

#include <stdlib.h>

struct fromage {
  int placeholder; /* TODO: series index, in-memory chunks, WAL handle */
};

fromage_t *fromage_open(const char *path) {
  (void)path;
  return calloc(1, sizeof(fromage_t));
}

void fromage_close(fromage_t *db) { free(db); }

int fromage_insert(fromage_t *db, const fromage_sample_t *sample) {
  (void)db;
  (void)sample;
  return -1; /* not implemented */
}

int fromage_query_range(fromage_t *db, const fromage_label_t *labels, size_t label_count,
                        int64_t start_ms, int64_t end_ms, fromage_sample_cb callback,
                        void *user_data) {
  (void)db;
  (void)labels;
  (void)label_count;
  (void)start_ms;
  (void)end_ms;
  (void)callback;
  (void)user_data;
  return -1; /* not implemented */
}
