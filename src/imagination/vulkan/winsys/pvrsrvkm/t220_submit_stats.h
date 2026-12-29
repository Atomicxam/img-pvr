/*
 * SPDX-License-Identifier: MIT
 *
 * Contador de reintentos de envío (solo diagnóstico, no cambia el comportamiento).
 * Con T220_SUBMIT_STATS=<archivo> agrega una línea acumulada en el primer envío
 * y luego cada 256. Las cifras son por proceso y por tipo de trabajo.
 */
#ifndef T220_SUBMIT_STATS_H
#define T220_SUBMIT_STATS_H

#include <inttypes.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "util/os_time.h"

struct t220_submit_stats {
   _Atomic uint64_t submits, with_retry, retries, max_run, retry_ns;
};

/* Se llama solo cuando el envío devolvió VK_NOT_READY; siempre pide reintentar. */
static inline bool t220_submit_retry(uint64_t *run, uint64_t *start_ns)
{
   if ((*run)++ == 0)
      *start_ns = os_time_get_nano();
   return true;
}

static inline void t220_submit_done(struct t220_submit_stats *s, const char *type,
                                    uint64_t run, uint64_t start_ns)
{
   const char *path = getenv("T220_SUBMIT_STATS");
   if (!path)
      return;

   if (run) {
      atomic_fetch_add(&s->with_retry, 1);
      atomic_fetch_add(&s->retries, run);
      atomic_fetch_add(&s->retry_ns, os_time_get_nano() - start_ns);

      uint64_t max = atomic_load(&s->max_run);
      while (run > max && !atomic_compare_exchange_weak(&s->max_run, &max, run))
         ;
   }

   const uint64_t n = atomic_fetch_add(&s->submits, 1) + 1;
   if (n != 1 && n % 256)
      return;

   FILE *f = fopen(path, "ae");
   if (!f)
      return;

   fprintf(f,
           "pid=%d tipo=%s envios=%" PRIu64 " con_reintento=%" PRIu64
           " reintentos=%" PRIu64 " racha_max=%" PRIu64 " reintento_us=%" PRIu64 "\n",
           (int)getpid(), type, n, atomic_load(&s->with_retry),
           atomic_load(&s->retries), atomic_load(&s->max_run),
           atomic_load(&s->retry_ns) / 1000);
   fclose(f);
}

#endif /* T220_SUBMIT_STATS_H */
