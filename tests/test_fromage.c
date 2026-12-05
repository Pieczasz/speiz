#include <criterion/criterion.h>

#include "fromage/fromage.h"

Test(db, open_close) {
  fromage_t *db = fromage_open("test.db");
  cr_assert_not_null(db);
  fromage_close(db);
}
