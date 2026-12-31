/* sacj_test.c: temporary test. Loads libsacj.so inside the Crash app, starts the
 * GTA engine with the files in /storage/emulated/0/reSA and shows the result.
 * Everything printed goes to reSA/sacj_log.txt. */
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define GTA_DIR "/storage/emulated/0/reSA"

static void show(const char *text)
{
    fprintf(stderr, "sacj test: %s\n", text);
    fflush(stderr);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "CJ engine test", text, NULL);
}

static void *sacj_test_run(void *unused)
{
    int (*init)(const char *);
    char cwd[1024], text[512];
    void *lib;
    int fd, ok;

    (void)unused;
    sleep(8);
    fd = open(GTA_DIR "/sacj_log.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        show("Cannot write in the reSA folder. Allow 'All files access' for this app, then open it again.");
        return NULL;
    }
    dup2(fd, 1);
    dup2(fd, 2);
    close(fd);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    lib = dlopen("libsacj.so", RTLD_NOW | RTLD_LOCAL);
    init = lib ? (int (*)(const char *))dlsym(lib, "sacj_init") : NULL;
    if (!init) {
        snprintf(text, sizeof text, "FAILED to load:\n%s", dlerror());
        show(text);
        return NULL;
    }
    mkdir(GTA_DIR "/sacj_user", 0755);
    setenv("GTASA_USER_DIR", GTA_DIR "/sacj_user", 1);
    if (!getcwd(cwd, sizeof cwd))
        cwd[0] = 0;
    fprintf(stderr, "sacj test: starting the engine\n");
    ok = init(GTA_DIR);
    if (cwd[0] && chdir(cwd) != 0) /* the engine moves to its data folder */
        fprintf(stderr, "sacj test: could not restore the folder\n");
    show(ok ? "GTA engine STARTED" : "sacj_init returned 0: send sacj_log.txt");
    return NULL;
}

__attribute__((constructor)) static void sacj_test_start(void)
{
    pthread_attr_t attr;
    pthread_t thread;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16 * 1024 * 1024); /* the engine expects a big stack */
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&thread, &attr, sacj_test_run, NULL);
    pthread_attr_destroy(&attr);
}
