#include "SerialManager.hpp"
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <cerrno>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
namespace hv {
namespace {
speed_t speed(int baud) {
    switch(baud) {case 9600:return B9600;case 19200:return B19200;case 38400:return B38400;
        case 57600:return B57600;case 115200:return B115200;case 230400:return B230400;
        default:throw std::invalid_argument("Unsupported UART baud rate");}
}
int open_uart(const std::string &device,int baud,termios &previous) {
    auto rate=speed(baud);
    int fd=open(device.c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
    if(fd<0)throw std::runtime_error("UART open "+device+": "+strerror(errno));
    if(tcgetattr(fd,&previous)<0){close(fd);throw std::runtime_error("UART tcgetattr failed");}
    termios settings=previous;cfmakeraw(&settings);
    settings.c_cflag=(settings.c_cflag&~(CSIZE|PARENB|CSTOPB|CRTSCTS))|CS8|CLOCAL|CREAD;
    settings.c_cc[VMIN]=0;settings.c_cc[VTIME]=0;
    cfsetispeed(&settings,rate);cfsetospeed(&settings,rate);
    if(ioctl(fd,TIOCEXCL)<0||tcsetattr(fd,TCSANOW,&settings)<0) {
        close(fd);throw std::runtime_error("UART exclusive ownership/configuration failed");
    }
    return fd;
}
bool write_packet(int fd,const std::string &packet,const std::atomic<bool> &stop) {
    std::size_t offset=0;auto deadline=Clock::now()+std::chrono::milliseconds(250);
    while(offset<packet.size()&&!stop) {
        int remaining=int(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count());
        if(remaining<=0)return false;
        pollfd p{fd,POLLOUT,0};int ready=poll(&p,1,std::min(remaining,50));
        if(ready<0){if(errno==EINTR)continue;return false;}
        if(!ready)continue;
        if(p.revents&(POLLERR|POLLHUP|POLLNVAL))return false;
        auto n=write(fd,packet.data()+offset,packet.size()-offset);
        if(n>0)offset+=std::size_t(n);
        else if(n<0&&errno!=EAGAIN&&errno!=EINTR)return false;
    }
    if(offset!=packet.size())return false;
    // Bound the kernel TX backlog too. Do not let a fast producer fill the
    // tty driver's queue with stale coordinates. No tcdrain() without a deadline.
    while(!stop && Clock::now()<deadline){
        int queued=0;
        if(ioctl(fd,TIOCOUTQ,&queued)<0)return false;
        if(queued==0){
            int line_status=0;
            if(ioctl(fd,TIOCSERGETLSR,&line_status)<0 || (line_status&TIOCSER_TEMT))return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}
}
SerialManager::SerialManager(const std::string &device,int baud,bool verify_echo):verify_echo_(verify_echo) {
    fd_=open_uart(device,baud,previous_);saved_=true;
    if(verify_echo_)tcflush(fd_,TCIOFLUSH);
    try {writer_=std::thread(&SerialManager::write_loop,this);}
    catch(...){tcsetattr(fd_,TCSANOW,&previous_);close(fd_);throw;}
}
SerialManager::~SerialManager() {
    finish();
    if(fd_>=0){if(saved_)tcsetattr(fd_,TCSANOW,&previous_);ioctl(fd_,TIOCNXCL);close(fd_);}
}
void SerialManager::finish(){queue_.close();if(writer_.joinable())writer_.join();stop_=true;}
std::string SerialManager::encode(const std::vector<Detection>& detections,std::size_t limit) {
    std::ostringstream out;out.imbue(std::locale::classic());std::size_t count=0;
    for(const auto &d:detections) {
        if(limit&&count>=limit)break;
        out<<std::fixed<<std::setprecision(1)<<d.box.x<<','<<d.box.x+d.box.width<<','
           <<d.box.y<<','<<d.box.y+d.box.height<<'\n';
        ++count;if(out.tellp()>4096)throw std::runtime_error("UART payload exceeds bounded packet size");
    }
    return out.str();
}
void SerialManager::send(const std::vector<Detection>& detections,std::size_t limit) {
    if(errors)return;
    auto packet=encode(detections,limit);if(!packet.empty())queue_.push(std::move(packet));
}
void SerialManager::write_loop() {
    while(!stop_) {
        auto packet=queue_.pop();if(!packet){if(queue_.finished())break;continue;}
        if(!write_packet(fd_,*packet,stop_)) {
            if(!stop_){++errors;++timeouts;std::cerr<<"UART writer failed/timed out; transmission disabled (possible partial line)\n";}
            break; // Never append another packet to a potentially truncated line.
        }
        ++sent;
        if(verify_echo_){
            std::string echo;auto deadline=Clock::now()+std::chrono::milliseconds(300);
            while(Clock::now()<deadline&&echo.size()<packet->size()){
                pollfd event{fd_,POLLIN,0};
                if(poll(&event,1,20)>0){char data[4096];auto n=read(fd_,data,sizeof(data));if(n>0)echo.append(data,std::size_t(n));}
            }
            if(echo!=*packet){++errors;std::cerr<<"UART echo verification failed\n";break;}
            ++verified;
        }
    }
}
bool SerialManager::loopback(const std::string &device,int baud) {
    termios previous{};int fd=open_uart(device,baud,previous);
    struct Guard {int fd;termios old;~Guard(){tcsetattr(fd,TCSANOW,&old);ioctl(fd,TIOCNXCL);close(fd);}} guard{fd,previous};
    tcflush(fd,TCIOFLUSH);
    std::atomic<bool> stop{false};
    const std::string expected=encode({{0,"loopback",.875F,{100,200,20,40}}});
    if(!write_packet(fd,expected,stop))return false;
    std::string received;auto deadline=Clock::now()+std::chrono::seconds(2);
    while(Clock::now()<deadline&&received.size()<expected.size()) {
        pollfd p{fd,POLLIN,0};if(poll(&p,1,100)>0) {
            char data[128];auto n=read(fd,data,sizeof(data));if(n>0)received.append(data,std::size_t(n));
        }
    }
    std::cout<<"UART loopback transmitted "<<expected.size()<<" bytes; received "<<received.size()<<" bytes\n";
    return received==expected;
}
}
