#ifndef SHIGUANG_TEST_COMMON_H
#define SHIGUANG_TEST_COMMON_H

#include "shiguang/core/error.h"
#include "shiguang/core/util.h"
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static inline char *test_make_workdir(const char *tag) {
  char tmpl[256];
  snprintf(tmpl, sizeof(tmpl), "sgtest-%s-XXXXXX", tag ? tag : "run");
  char *dir = mkdtemp(tmpl);
  assert(dir != NULL);
  return sg_strdup(dir);
}

static inline void test_rm_rf(const char *path) {
  if (!path || !path[0]) return;
  struct stat st;
  if (lstat(path, &st) != 0) return;
  if (S_ISDIR(st.st_mode)) {
    DIR *d = opendir(path);
    if (d) {
      struct dirent *ent;
      while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char *sub = sg_path_join(path, ent->d_name);
        test_rm_rf(sub);
        free(sub);
      }
      closedir(d);
    }
    rmdir(path);
  } else {
    unlink(path);
  }
}

#endif
