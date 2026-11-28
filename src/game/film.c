/*
 * FILM: unpacking a film takes no emulated time.
 *
 * FILM starts the intro's music (song 1, 0800:3324) before it unpacks the first film
 * (LZHUF, 0800:04D1, called by 0800:0469 once for the size and once for the data).
 * Unpacking 01.ENZ takes about 45 million instructions, which the port's clock (20
 * million a second) turned into two seconds of music over the Psygnosis logo; in
 * DOSBox at its usual speed, as on a fast PC, the music starts with the film. So the
 * original routine runs here to its return and the clock is put back: the result is
 * the original's, only the time it took is not counted.
 */
#include "native.h"

void native_film_unpack(void)
{
    uint64_t icount = cpu.icount;
    rt_run_original(RET_NEAR);
    cpu.icount = icount;
    charge(1000);
}
