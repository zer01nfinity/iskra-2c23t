#include "../src/hw.h"
#include "../src/bootloader.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t registers[1024];
static uint16_t registers16[1024];
static uint32_t *test_reg(uint32_t addr) {
    assert(addr < FLASH_R_BASE || addr >= FLASH_R_BASE + 0x100u);
    return &registers[(addr / 4u) % 1024u];
}
#undef REG32
#define REG32(addr) (*test_reg(addr))
#undef REG16
#define REG16(addr) (registers16[((addr) / 2u) % 1024u])
#include "../src/usb_msc.c"

static uint8_t disk[40u * 1024u * 1024u];
static uint8_t source_data[BOOTLOADER_SIZE];
static uint8_t readable;
static uint8_t valid_vectors;
static uint8_t update_busy;
static unsigned writes;
static unsigned fail_write;
static uint32_t corrupt_addr;
static uint8_t corrupt_pending;
static uint8_t last_progress;
static uint8_t saw_completion;

uint8_t bootloader_readable(void) { return readable; }
uint8_t bootloader_vectors_valid(const uint8_t *data) { assert(data == source_data); return valid_vectors; }
const uint8_t *bootloader_source(void) { return source_data; }
uint32_t bootloader_crc32(const uint8_t *data, uint32_t len) {
    assert(data == source_data && len == BOOTLOADER_SIZE); return 0x12345678u;
}
uint16_t bootloader_describe(char *out, uint16_t capacity, uint32_t crc, const char *version) {
    assert(capacity >= 64u && crc == 0x12345678u && !strcmp(version, "v2026.10.1"));
    strcpy(out, "bootloader metadata\r\nCRC32: 12345678\r\n");
    return (uint16_t)strlen(out);
}
void w25q_init(void) {}
uint32_t w25q_capacity_bytes(void) { return sizeof(disk); }
uint8_t w25q_read(uint32_t addr, uint8_t *dst, uint16_t len) {
    assert(addr <= sizeof(disk) && len <= sizeof(disk) - addr);
    memcpy(dst, disk + addr, len);
    if (corrupt_pending && addr == corrupt_addr) { dst[0] ^= 1u; corrupt_pending = 0; }
    return 1;
}
uint8_t w25q_write_sector(uint32_t addr, const uint8_t *src) {
    assert(!(addr % MSC_SECTOR_SIZE) && addr <= sizeof(disk) - MSC_SECTOR_SIZE);
    if (++writes == fail_write) return 0;
    memcpy(disk + addr, src, MSC_SECTOR_SIZE);
    return 1;
}
void delay_ms(uint32_t ms) { (void)ms; }
void fw_update_status(fw_update_status_t *status) {
    memset(status, 0, sizeof(*status));
    if (update_busy) status->state = FW_UPDATE_STATE_STAGING;
}
uint8_t screenshot_render_current(uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i) dst[i] = (uint8_t)(offset + i);
    return 1;
}
static void progress(uint8_t percent) {
    assert(percent >= last_progress && percent <= 100);
    last_progress = percent;
    saw_completion |= percent == 100;
}

static raw_fat_volume_t setup(uint16_t sector_bytes, uint8_t type, uint8_t spc) {
    raw_fat_volume_t fat;
    memset(disk, 0, sizeof(disk));
    memset(registers, 0, sizeof(registers));
    memset(registers16, 0, sizeof(registers16));
    usb_ready = usb_configured = 0;
    msc_state = MSC_IDLE;
    raw_write_loaded = raw_write_dirty = raw_write_failed = 0;
    raw_update_scan_pending = raw_update_streaming = msc_update_candidate = 0;
    readable = valid_vectors = 1;
    update_busy = corrupt_pending = saw_completion = last_progress = 0;
    writes = fail_write = 0;
    for (unsigned i = 0; i < sizeof(source_data); ++i) source_data[i] = (uint8_t)(i * 31u);
    uint32_t clusters = type == FAT_TYPE_12 ? 600u : (type == FAT_TYPE_16 ? 4200u : 66000u);
    // FAT32 uses a small synthetic BPB but enough clusters to select the type.
    uint32_t fat_sectors = type == FAT_TYPE_32 ? 520u : 24u;
    uint32_t root_sectors = type == FAT_TYPE_32 ? 0 : 2;
    uint32_t total = 1u + 2u * fat_sectors + root_sectors + clusters * spc;
    disk[0] = 0xEB;
    put_le16(disk + 11, sector_bytes);
    disk[13] = spc;
    put_le16(disk + 14, 1);
    disk[16] = 2;
    put_le16(disk + 17, (uint16_t)(root_sectors * sector_bytes / 32u));
    put_le32(disk + 32, total);
    if (type == FAT_TYPE_32) {
        put_le32(disk + 36, fat_sectors);
        put_le32(disk + 44, 2);
    } else {
        put_le16(disk + 22, (uint16_t)fat_sectors);
    }
    disk[510] = 0x55; disk[511] = 0xAA;
    assert(raw_fat_mount(&fat) && fat.type == type);
    if (type == FAT_TYPE_32) {
        for (uint8_t copy = 0; copy < fat.fat_count; ++copy)
            assert(raw_fat_write_entry_copy(&fat, copy, 2, 0x0FFFFFFFu));
    }
    uint8_t *root = disk + fat.root_lba * sector_bytes;
    memcpy(root, "KEEP    CSV", 11);
    root[11] = 0x20;
    // Garbage after the end marker must not become visible after export.
    memset(root + 96, 0xAB, 32);
    writes = 0;
    return fat;
}

static void check_file(const raw_fat_volume_t *fat, const uint8_t *entry,
                       const uint8_t *expected, uint32_t size) {
    assert(le32_at(entry + 28) == size && entry[12] == 0x18);
    uint32_t cluster = (uint32_t)entry[26] | ((uint32_t)entry[27] << 8) |
        ((uint32_t)entry[20] << 16) | ((uint32_t)entry[21] << 24);
    uint32_t offset = 0;
    while (offset < size) {
        uint32_t bytes = (uint32_t)fat->bytes_per_sector * fat->sectors_per_cluster;
        if (bytes > size - offset) bytes = size - offset;
        assert(!memcmp(disk + raw_fat_cluster_lba(fat, cluster) * fat->bytes_per_sector,
                       expected + offset, bytes));
        offset += bytes;
        assert(raw_fat_next_cluster(fat, cluster, &cluster));
    }
    assert(raw_fat_cluster_is_eoc(fat, cluster));
}

static void test_export(uint16_t sector_bytes, uint8_t type, uint8_t spc) {
    raw_fat_volume_t fat = setup(sector_bytes, type, spc);
    usb_ready = usb_configured = 1;
    assert(usb_msc_export_bootloader("v2026.10.1", progress) == BOOT_EXPORT_OK);
    assert(usb_ready && !usb_configured && saw_completion);
    uint8_t *root = disk + fat.root_lba * sector_bytes;
    assert(!memcmp(root, "KEEP    CSV", 11));
    assert(!memcmp(root + 32, BOOTLOADER_FAT_NAME, 11));
    assert(!memcmp(root + 64, BOOTLOADER_FAT_INFO_NAME, 11));
    assert(root[96] == 0);
    assert(!root_entry_name_has_f2c23t(root + 32));
    raw_fat_file_t update;
    assert(!raw_fat_find_update_file(&fat, &update));
    check_file(&fat, root + 32, source_data, BOOTLOADER_SIZE);
    const char *info = "bootloader metadata\r\nCRC32: 12345678\r\n";
    check_file(&fat, root + 64, (const uint8_t *)info, (uint32_t)strlen(info));
    for (uint32_t off = 0; off < fat.sectors_per_fat * sector_bytes; ++off)
        assert(disk[fat.fat_lba * sector_bytes + off] ==
               disk[(fat.fat_lba + fat.sectors_per_fat) * sector_bytes + off]);
    source_data[9] ^= 0x5Au;
    last_progress = saw_completion = 0;
    assert(usb_msc_export_bootloader("v2026.10.1", progress) == BOOT_EXPORT_OK);
    check_file(&fat, root + 32, source_data, BOOTLOADER_SIZE);
    assert(saw_completion && !memcmp(root, "KEEP    CSV", 11));
    assert(root[96] == 0);
    uint32_t allocated = 0;
    for (uint32_t cluster = 2; cluster <= raw_fat_cluster_count(&fat) + 1u; ++cluster) {
        uint32_t value;
        assert(raw_fat_next_cluster(&fat, cluster, &value));
        allocated += value != 0;
    }
    uint32_t cluster_bytes = (uint32_t)fat.bytes_per_sector * fat.sectors_per_cluster;
    assert(allocated == (BOOTLOADER_SIZE + cluster_bytes - 1u) / cluster_bytes + 1u +
           (fat.type == FAT_TYPE_32));
}

static void test_failures(void) {
    raw_fat_volume_t fat = setup(512, FAT_TYPE_12, 1);
    readable = 0;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_PROTECTED && !writes);
    readable = 1; valid_vectors = 0;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_INVALID && !writes);
    valid_vectors = 1; update_busy = 1;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_BUSY && !writes);
    update_busy = 0; msc_state = MSC_SEND_CSW;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_BUSY && !writes);
    msc_state = MSC_IDLE; disk[510] = 0;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_STORAGE_ERROR && !writes);
    fat = setup(512, FAT_TYPE_12, 1);
    fail_write = 2;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_STORAGE_ERROR);
    uint8_t *root = disk + fat.root_lba * fat.bytes_per_sector;
    assert(root[32] == 0);
    fat = setup(512, FAT_TYPE_12, 1);
    corrupt_addr = raw_fat_cluster_lba(&fat, 2) * fat.bytes_per_sector;
    corrupt_pending = 1;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_VERIFY_ERROR);
    assert(disk[fat.root_lba * fat.bytes_per_sector + 32] == 0);
    fat = setup(512, FAT_TYPE_12, 1);
    for (uint32_t cluster = 2; cluster <= raw_fat_cluster_count(&fat) + 1u; ++cluster)
        assert(raw_fat_write_entry_copy(&fat, 0, cluster, 0x0FFFu));
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_NO_SPACE);
    // Fail once during FAT publication; rollback must free all new clusters.
    fat = setup(512, FAT_TYPE_12, 1);
    fail_write = BOOTLOADER_SIZE / 512u + 3u;
    assert(usb_msc_export_bootloader("v2026.10.1", 0) == BOOT_EXPORT_STORAGE_ERROR);
    assert(disk[fat.root_lba * fat.bytes_per_sector + 32] == 0);
    for (uint32_t cluster = 2; cluster <= raw_fat_cluster_count(&fat) + 1u; ++cluster) {
        uint32_t value;
        assert(raw_fat_next_cluster(&fat, cluster, &value) && !value);
    }
}

static void test_screenshot(void) {
    raw_fat_volume_t fat = setup(512, FAT_TYPE_12, 1);
    assert(usb_msc_store_screenshot());
    uint8_t *entry = disk + fat.root_lba * fat.bytes_per_sector + 32;
    assert(!memcmp(entry, "IMG_01  BMP", 11));
    uint8_t *expected = malloc(SCREENSHOT_FILE_SIZE);
    assert(expected);
    for (uint32_t i = 0; i < SCREENSHOT_FILE_SIZE; ++i) expected[i] = (uint8_t)i;
    check_file(&fat, entry, expected, SCREENSHOT_FILE_SIZE);
    free(expected);
}

static void mark(raw_file_numbers_t *n, uint16_t i) {
    n->used[i >> 3] = (uint8_t)(n->used[i >> 3] | (1u << (i & 7u)));
    if (!n->have_max || i > n->max_index) { n->have_max = 1; n->max_index = i; }
}

// After IMG_99 the next number must be a free one, never a duplicate name.
static void test_file_numbers(void) {
    raw_file_numbers_t n = {{0}, 0, 0};
    assert(raw_file_numbers_next(&n) == 1);
    mark(&n, 1); mark(&n, 7);
    assert(raw_file_numbers_next(&n) == 8);
    mark(&n, 99);
    assert(raw_file_numbers_next(&n) == 2);       // lowest gap once 99 exists
    for (uint16_t i = 1; i <= 99; ++i) mark(&n, i);
    assert(raw_file_numbers_next(&n) == 0);       // full: refuse instead of overwriting
    raw_file_numbers_t only_zero = {{0}, 0, 0};
    mark(&only_zero, 0);
    assert(raw_file_numbers_next(&only_zero) == 1);
}

static void test_usb_descriptors(void) {
    // device: composite with IAD
    assert(usb_device_desc[0] == 18 && usb_device_desc[4] == 0xEF && usb_device_desc[5] == 0x02 &&
           usb_device_desc[6] == 0x01);
    // configuration: total length and descriptor chain are consistent
    uint16_t total = (uint16_t)(usb_config_desc[2] | (usb_config_desc[3] << 8));
    assert(total == sizeof(usb_config_desc));
    uint8_t interfaces = 0, endpoints = 0, iads = 0;
    uint8_t ep_seen[16] = {0};
    for (uint16_t off = 0; off < sizeof(usb_config_desc);) {
        uint8_t len = usb_config_desc[off], type = usb_config_desc[off + 1];
        assert(len >= 2 && off + len <= sizeof(usb_config_desc));
        if (type == 4) ++interfaces;
        if (type == 11) ++iads;
        if (type == 5) {
            uint8_t addr = usb_config_desc[off + 2];
            uint8_t slot = (uint8_t)((addr & 0x0F) | ((addr & 0x80) ? 8 : 0));
            assert(!ep_seen[slot]);
            ep_seen[slot] = 1;
            ++endpoints;
        }
        off = (uint16_t)(off + len);
    }
    assert(interfaces == usb_config_desc[4] && interfaces == 3 && iads == 1 && endpoints == 5);
    // packet memory: buffers do not overlap and fit into 512 bytes after the BTABLE
    assert(USB_EP0_TX >= 64 && USB_EP0_RX >= USB_EP0_TX + USB_EP0_SIZE && USB_EP1_TX >= USB_EP0_RX + USB_EP0_SIZE);
    assert(USB_EP1_RX >= USB_EP1_TX + USB_EP1_SIZE && USB_EP2_TX >= USB_EP1_RX + USB_EP1_SIZE);
    assert(USB_EP3_TX >= USB_EP2_TX + USB_EP2_SIZE && USB_EP3_RX >= USB_EP3_TX + USB_EP3_SIZE);
    assert(USB_EP3_RX + USB_EP3_SIZE <= 512);
    // string index 4 names the serial port
    assert(make_string_desc(4) > 2);
}

static void host_send_out(const uint8_t *data, uint16_t len) {
    pma_write(USB_EP3_RX, data, len);
    USB_PMA16(3 * 8 + 6) = (uint16_t)(len & 0x3FFu);
    ep3_out();
}

static uint16_t host_take_in(uint8_t *dst) {
    uint16_t len = (uint16_t)(USB_PMA16(3 * 8 + 2) & 0x3FFu);
    pma_read(USB_EP3_TX, dst, len);
    return len;
}

static void test_cdc_data_path(void) {
    usb_ready = 1;
    usb_configured = 1;
    cdc_configure_endpoints(1);
    assert(!usb_cdc_connected());                 // no terminal yet

    // OUT: bytes arrive in order; data alone marks the host active
    uint8_t pkt[64];
    for (int i = 0; i < 64; ++i) pkt[i] = (uint8_t)i;
    host_send_out(pkt, 64);
    host_send_out(pkt, 10);
    assert(usb_cdc_connected());
    uint8_t got[300];
    uint16_t n = usb_cdc_read(got, sizeof(got));
    assert(n == 74 && got[0] == 0 && got[63] == 63 && got[64] == 0 && got[73] == 9);
    // flow control: the endpoint NAKs once less than a packet is free
    for (int k = 0; k < 3; ++k) host_send_out(pkt, 64);
    assert(cdc_rx_paused);
    n = usb_cdc_read(got, sizeof(got));
    assert(n == 192 && !cdc_rx_paused);

    // IN: data leaves in 64-byte packets, a full last packet is followed by a ZLP
    uint8_t msg[200];
    for (int i = 0; i < 200; ++i) msg[i] = (uint8_t)(i * 7);
    assert(usb_cdc_write(msg, 128));
    uint8_t rx[1024];
    uint16_t total = 0, len;
    unsigned packets = 0, zlps = 0;
    while (cdc_tx_busy) {
        len = host_take_in(rx + total);
        if (!len) ++zlps;
        total = (uint16_t)(total + len);
        ++packets;
        ep3_in();
    }
    assert(total == 128 && packets == 3 && zlps == 1 && !memcmp(rx, msg, 128));
    assert(usb_cdc_write(msg, 100));
    total = 0;
    zlps = 0;
    while (cdc_tx_busy) {
        len = host_take_in(rx + total);
        if (!len) ++zlps;
        total = (uint16_t)(total + len);
        ep3_in();
    }
    assert(total == 100 && zlps == 0 && !memcmp(rx, msg, 100));

    // the host stops reading: the first write gives up, later ones fail at once
    static uint8_t big[CDC_TX_RING * 2];
    assert(!usb_cdc_write(big, sizeof(big)));
    assert(cdc_tx_stalled);
    assert(!usb_cdc_write(msg, 1));
    host_take_in(rx);
    ep3_in();                                     // the host reads again
    assert(!cdc_tx_stalled);

    // SET_LINE_CODING data stage is accepted; a wrong length is refused
    uint8_t setup[8] = {0x21, 0x20, 0, 0, 1, 0, 7, 0};
    usb_handle_setup(setup);
    assert(ep0_state == EP0_RX_DATA);
    uint8_t coding[7] = {0x00, 0x96, 0x00, 0x00, 0, 0, 8};   // 38400 8N1
    pma_write(USB_EP0_RX, coding, 7);
    USB_PMA16(0 * 8 + 6) = 7;
    ep0_rx();
    assert(!memcmp(cdc_line_coding, coding, 7) && ep0_state == EP0_TX_STATUS);
    uint8_t bad_coding[8] = {0x21, 0x20, 0, 0, 1, 0, 9, 0};
    ep0_state = EP0_IDLE;
    usb_handle_setup(bad_coding);
    assert(ep0_state != EP0_RX_DATA);

    // DTR edges start a clean session: queued TX and half-typed RX are dropped
    host_send_out((const uint8_t *)"HALF", 4);
    assert(cdc_ring_used(&cdc_rx) == 4);
    uint8_t dtr[8] = {0x21, 0x22, 1, 0, 1, 0, 0, 0};
    usb_handle_setup(dtr);
    assert(cdc_dtr == 1 && cdc_ring_used(&cdc_rx) == 0 && usb_cdc_connected());
    uint8_t dtr_off[8] = {0x21, 0x22, 0, 0, 1, 0, 0, 0};
    usb_handle_setup(dtr_off);
    assert(cdc_dtr == 0 && !usb_cdc_connected());
    assert(!usb_cdc_write(msg, 4));               // nobody is listening
    usb_ready = 0;
    usb_configured = 0;
}

// Writing CTR_RX/CTR_TX as 0 clears them, so every status update must write
// them as 1 or a transfer completion that lands mid-update is lost.
static void test_endpoint_register_writes(void) {
    USB_EPR(3) = 0;
    ep_set_tx_stat(3, USB_STAT_VALID);
    assert((USB_EPR(3) & (USB_EP_CTR_RX | USB_EP_CTR_TX)) == (USB_EP_CTR_RX | USB_EP_CTR_TX));
    USB_EPR(3) = 0;
    ep_set_rx_stat(3, USB_STAT_VALID);
    assert((USB_EPR(3) & (USB_EP_CTR_RX | USB_EP_CTR_TX)) == (USB_EP_CTR_RX | USB_EP_CTR_TX));
    // CLEAR_FEATURE(ENDPOINT_HALT) on EP3 OUT writes back the set DTOG_RX bit (toggles it to 0)
    USB_EPR(3) = USB_EP_DTOG_RX | USB_EP_DTOG_TX | 3u;
    uint8_t clear_halt[8] = {0x02, 0x01, 0, 0, 0x03, 0, 0, 0};
    usb_handle_setup(clear_halt);
    assert((USB_EPR(3) & USB_EP_DTOG_RX) && !(USB_EPR(3) & USB_EP_DTOG_TX));
}

int main(void) {
    test_export(512, FAT_TYPE_12, 1);
    test_export(4096, FAT_TYPE_12, 2);
    test_export(512, FAT_TYPE_16, 1);
    test_export(512, FAT_TYPE_32, 1);
    test_failures();
    test_screenshot();
    test_file_numbers();
    test_usb_descriptors();
    test_cdc_data_path();
    test_endpoint_register_writes();
    puts("bootloader FAT export checks passed (" HW_TARGET_NAME ")");
}
