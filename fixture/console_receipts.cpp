#include <iostream>
#include <string>

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.rfind("accepted packet=", 0) == 0 || line.rfind("cut_count=", 0) == 0) {
            std::cout << line << '\n';
        }
    }
    return std::cin.bad() ? 1 : 0;
}
