#include <stdio.h>
#include <stdint.h>

int main(void) {
    int64_t sum = 0;
    for (int64_t i = 0; i < 10000000; i++) {
        sum += (i * 3) + 1;
    }
    printf("%lld\n", (long long)sum);
    return 0;
}
