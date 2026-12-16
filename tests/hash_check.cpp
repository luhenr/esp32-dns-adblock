#include <cstdio>
#include <cstring>
#include "../firmware/esp32_dns_adblock/dns_core.h"
int main(int argc, char** argv) {
  for (int i = 1; i < argc; i++) printf("%s %016llx\n", argv[i], (unsigned long long)adblock::fnv1a64(argv[i], strlen(argv[i])));
}
