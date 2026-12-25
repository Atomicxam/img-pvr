/* SPDX-License-Identifier: MIT */
#ifndef PVR_ENV_H
#define PVR_ENV_H

#include <stdlib.h>

#include "util/u_atomic.h"

/* Whether the environment variable is set. The answer is kept per call site: these checks are in
 * the path of every kernel call and getenv() walks the whole environment each time.
 */
#define pvr_env_once(name)                                 \
   ({                                                      \
      static int _cached;                                  \
      int _value = p_atomic_read(&_cached);                \
      if (!_value) {                                       \
         _value = getenv(name) ? 2 : 1;                    \
         p_atomic_set(&_cached, _value);                   \
      }                                                    \
      _value == 2;                                         \
   })

#endif /* PVR_ENV_H */
