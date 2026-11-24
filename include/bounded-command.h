#pragma once
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
// Bounded fixed-argv control calls. The child clears loader variables and has
// its process group so a timed-out helper cannot hold the UI indefinitely.
static inline bool run_command(const char *const *args,std::size_t limit,std::string &out) {
    // Allocate before forking so bounded reads cannot throw with a live child.
    out.clear();out.reserve(limit);
    int fds[2];if(pipe(fds))return false;
    pid_t child=fork();
    if(child<0){close(fds[0]);close(fds[1]);return false;}
    if(child==0) {
        setpgid(0,0);close(fds[0]);if(dup2(fds[1],STDOUT_FILENO)<0)_exit(127);close(fds[1]);
        int quiet=open("/dev/null",O_RDWR);if(quiet>=0){dup2(quiet,STDIN_FILENO);dup2(quiet,STDERR_FILENO);close(quiet);}
        unsetenv("LD_PRELOAD");unsetenv("LD_LIBRARY_PATH");
        execv(args[0],const_cast<char *const *>(args));_exit(127);
    }
    setpgid(child,child);close(fds[1]);fcntl(fds[0],F_SETFL,O_NONBLOCK);
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    bool good=true,done=false,eof=false;int status=0;
    while(!done||!eof) {
        char data[4096];ssize_t n=read(fds[0],data,sizeof data);
        if(n>0){if(static_cast<std::size_t>(n)>limit-out.size()){good=false;break;}out.append(data,static_cast<std::size_t>(n));}
        else if(n==0)eof=true;
        else if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR){good=false;break;}
        if(!done){pid_t result=waitpid(child,&status,WNOHANG);if(result==child)done=true;else if(result<0&&errno!=EINTR){good=false;break;}}
        if(done&&eof)break;
        if(std::chrono::steady_clock::now()>=deadline){good=false;break;}
        pollfd fd{fds[0],POLLIN|POLLHUP,0};(void)poll(&fd,1,20);
    }
    close(fds[0]);
    if(!good) {
        // The providers helper handles TERM by killing and reaping catalogue
        // workers in their groups. Give that handler a bounded opportunity
        // before escalating; an unconditional KILL would strand those workers.
        kill(-child,SIGTERM);
        auto grace=std::chrono::steady_clock::now()+std::chrono::milliseconds(250);
        while(std::chrono::steady_clock::now()<grace) {
            if(!done) {
                pid_t result=waitpid(child,&status,WNOHANG);
                if(result==child)done=true;
                else if(result<0&&errno!=EINTR)break;
            }
            if(kill(-child,0)<0&&errno==ESRCH)break;
            (void)poll(nullptr,0,5);
        }
        if(kill(-child,0)==0||errno==EPERM)kill(-child,SIGKILL);
    }
    if(!done){pid_t result;do{result=waitpid(child,&status,0);}while(result<0&&errno==EINTR);if(result!=child)return false;}
    return good&&WIFEXITED(status)&&WEXITSTATUS(status)==0;
}
