#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <unistd.h>
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ofstream(std::string(argv[1]) + ".pid") << getpid();
    std::this_thread::sleep_for(std::chrono::seconds(10));
    return 1;
}
