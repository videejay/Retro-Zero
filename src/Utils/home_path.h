#ifndef CP0_HOME_PATH_H
#define CP0_HOME_PATH_H

#include <cstdlib>
#include <list>
#include <pwd.h>
#include <string>
#include <unistd.h>

// "<home of the current user>/<relative>", valid for the life of the process.
// ROMs, cores, saves and settings live beneath the home directory.
inline const char *home_path(const char *relative)
{
    static std::list<std::string> paths;
    const char *env = std::getenv("HOME");
    std::string home = env && env[0] == '/' ? env : "";
    if (home.empty()) {
        const passwd *user = getpwuid(getuid());
        home = user && user->pw_dir ? user->pw_dir : "/tmp";
    }
    paths.push_back(home + "/" + relative);
    return paths.back().c_str();
}

#endif // CP0_HOME_PATH_H
