/* td-error.h — TD shared error codes. */
#ifndef TD_ERROR_H
#define TD_ERROR_H

enum td_error {
  TD_OK = 0,
  TD_ERR_INVALID = -1,  /* bad argument */
  TD_ERR_NOMEM = -2,    /* allocation failed */
  TD_ERR_IO = -3,       /* syscall/io failure */
  TD_ERR_NOTFOUND = -4, /* key/entry missing */
  TD_ERR_ABI = -5,      /* module ABI mismatch */
  TD_ERR_BUSY = -6,     /* resource busy */
};

const char *td_error_strerror(int err);

#endif /* TD_ERROR_H */
