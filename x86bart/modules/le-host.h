#include "le-rv32.h"
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
static u8 *bart_le_buffer;
static bool bart_le_auth_kind(FILE *f, const char *kind) {
  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions))
    return false;
  int err = posix_spawn_file_actions_adddup2(&actions, fileno(f), STDIN_FILENO);
  char *args[] = {"python3", BART_LE_VERIFIER, (char *)kind, NULL};
  pid_t pid;
  if (!err)
    err = posix_spawnp(&pid, args[0], &actions, NULL, args, environ);
  posix_spawn_file_actions_destroy(&actions);
  if (err)
    return false;
  int status;
  return waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
         !WEXITSTATUS(status);
}
static void *bart_le_load(const char *path, size_t *bytes) {
  static Bart m;
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  long n = -1;
  if (!fseek(f, 0, SEEK_END))
    n = ftell(f);
  if (n < 336 || n > 80L + 0x300000 || fseek(f, 0, SEEK_SET)) {
    fclose(f);
    return NULL;
  }
  u8 *blob = malloc(n);
  bool ok = blob && fread(blob, 1, n, f) == (size_t)n && fgetc(f) == EOF &&
            !ferror(f);
  fclose(f);
  if (ok) {
    FILE *input = tmpfile();
    ok = input && fwrite(blob, 1, n, input) == (size_t)n &&
         !fseek(input, 0, SEEK_SET) && bart_le_auth_kind(input, "4");
    if (input)
      fclose(input);
  }
  const u32 *h = ok ? (const u32 *)(blob + 80) : NULL;
  if (!ok || !bart_le_valid(h, blob + 208, (size_t)n - 80) ||
      !bart_le_records(h, blob + 80)) {
    free(blob);
    return NULL;
  }
  m.generation = h[2];
  m.abi = 4;
  m.functions = 1;
  m.signature = 0;
  memcpy(&m.hint, blob + 208, 128);
  bart_le_buffer = blob;
  *bytes = n - 80;
  return &m;
}
