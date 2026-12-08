// dirent.h for the MSVC build: the directory listing the shared files use (opendir, readdir, closedir), over FindFirstFile.
#pragma once
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
struct dirent { char d_name[MAX_PATH]; };
struct DIR { HANDLE h; WIN32_FIND_DATAA fd; bool first; dirent e; };
inline DIR *opendir(const char *path)
{
	char pat[MAX_PATH]; snprintf(pat, sizeof(pat), "%s\\*", path);
	DIR *d = (DIR *)calloc(1, sizeof(DIR));
	d->h = FindFirstFileA(pat, &d->fd); d->first = true;
	if(d->h == INVALID_HANDLE_VALUE){ free(d); return nullptr; }
	return d;
}
inline dirent *readdir(DIR *d)
{
	if(!d->first && !FindNextFileA(d->h, &d->fd)) return nullptr;
	d->first = false; snprintf(d->e.d_name, sizeof(d->e.d_name), "%s", d->fd.cFileName);
	return &d->e;
}
inline int closedir(DIR *d) { FindClose(d->h); free(d); return 0; }
