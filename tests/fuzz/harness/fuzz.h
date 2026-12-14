/*
fuzz.h -- shared support for the libFuzzer harnesses.

Each harness links one engine's objects (built with make FUZZ=1) and drives
its real code. Engine state is set up once, in the first call, from a
private base directory of symlinks to the paks (fuzz.c). The engines run
under the simulator link with its socket on /dev/null: virtual clock and
network, console output swallowed.

Sys_Error and Sys_Quit call Fuzz_Hook through Sim_ErrorHook: inside
Fuzz_Call it longjmps back, so an input the engine rejects with a fatal
error is a rejection, not a crash. Memory errors are crashes (ASan).
*/

#ifndef EQ_FUZZ_H
#define EQ_FUZZ_H

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

extern jmp_buf	fuzz_jmp;
extern volatile int	fuzz_armed;
extern int	fuzz_errors;		/* Sys_Error/Sys_Quit caught so far */
extern char	fuzz_last_error[256];

/* Creates the base directory (once) and returns its path: id1/ holds
symlinks to the paks, qw/ holds qwprogs.dat. */
const char *Fuzz_Basedir (void);

/* Engine argv: "-basedir DIR -simfd FD -simaddr ADDR" then extra (NULL
ended). Installs the hook. The result is static. */
int Fuzz_Args (char ***argv, const char *simaddr, const char **extra);

/* DIR/rel in a static buffer. */
const char *Fuzz_Basedir_Sub (const char *rel);

/* Writes a file under the base directory, making directories. */
void Fuzz_WriteFile (const char *relpath, const uint8_t *data, size_t size);
void Fuzz_RemoveFile (const char *relpath);

/* Called by Sim_ErrorHook. */
void Fuzz_Hook (int quit, const char *text);

/* Calls fn(arg); returns 1 if a Sys_Error or Sys_Quit inside came back
here, else 0. */
int Fuzz_Call (void (*fn) (void *), void *arg);

/* Little-endian readers for structured inputs. */
typedef struct {
	const uint8_t	*data;
	size_t		size;
	size_t		pos;
} fuzz_reader_t;

int Fuzz_ReadByte (fuzz_reader_t *r);	/* -1 at the end */
int Fuzz_ReadShort (fuzz_reader_t *r);	/* -1 at the end */

/* The engine message buffer sizes harnesses split input into. */
#define FUZZ_MAX_PACKETS	64

#endif
