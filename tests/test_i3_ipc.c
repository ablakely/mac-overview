#include "i3_ipc.h"

#include <glib.h>
#include <string.h>

static void write_le32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static void test_incomplete_header(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    memcpy(header, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    g_assert_cmpint(i3_ipc_decode_header(header, I3_IPC_HEADER_SIZE - 1, &type, &size), ==, 0);
}

static void test_valid_header(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    memcpy(header, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(header + 6, 17);
    write_le32(header + 10, 4);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, &size), ==, 1);
    g_assert_cmpuint(size, ==, 17);
    g_assert_cmpuint(type, ==, 4);
}

static void test_bad_magic(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, &size), ==, -1);
}

static void test_oversized_payload(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    memcpy(header, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(header + 6, I3_IPC_MAX_PAYLOAD + 1U);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, &size), ==, -1);
}

static void test_null_arguments(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    g_assert_cmpint(i3_ipc_decode_header(NULL, sizeof(header), &type, &size), ==, -1);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), NULL, &size), ==, -1);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, NULL), ==, -1);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/i3-ipc/incomplete-header", test_incomplete_header);
    g_test_add_func("/i3-ipc/valid-header", test_valid_header);
    g_test_add_func("/i3-ipc/bad-magic", test_bad_magic);
    g_test_add_func("/i3-ipc/oversized-payload", test_oversized_payload);
    g_test_add_func("/i3-ipc/null-arguments", test_null_arguments);
    return g_test_run();
}
