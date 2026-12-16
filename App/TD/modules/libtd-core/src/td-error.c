/* td-error.c */
#include "td-error.h"

const char *td_error_strerror(int err) {
  switch (err) {
    case TD_OK:
      return "ok";
    case TD_ERR_INVALID:
      return "invalid argument";
    case TD_ERR_NOMEM:
      return "out of memory";
    case TD_ERR_IO:
      return "io error";
    case TD_ERR_NOTFOUND:
      return "not found";
    case TD_ERR_ABI:
      return "abi mismatch";
    case TD_ERR_BUSY:
      return "busy";
    default:
      return "unknown error";
  }
}
