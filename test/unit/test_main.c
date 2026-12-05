#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

void run_decode_tests(void);
void run_access_tests(void);

int main(void)
{
    UNITY_BEGIN();
    run_decode_tests();
    run_access_tests();
    return UNITY_END();
}
