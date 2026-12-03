/* User-space regression checks. Hardware and kernel callbacks are replaced below. */
#include "main.h"
#include "rtw88_pci_ring.h"
#include "rx.h"
#include "sec.h"
#include "fw.h"
#include "tx.h"
#include "ps.h"

static struct rtw_dev device;
static int last_write = -1, last_clear = -1;
static unsigned wake_count, free_count;
static u8 density_at_wakeup;
static void record_wakeup(void)
{
    density_at_wakeup = device.dm_info.scan_density;
    ++wake_count;
}

#undef mutex_lock
#undef mutex_unlock
#undef dev_kfree_skb_any
#undef rtw_dbg
#define mutex_lock(m) ((void)0)
#define mutex_unlock(m) ((void)0)
#define rtw_leave_lps_deep(d) ((void)0)
#define rtw_get_lps_deep_mode(d) 0
#define rtw_fw_download_rsvd_page(d) ((void)0)
#define rtw_hci_flush_all_queues(d, drop) ((void)0)
#define rtw_mac_flush_all_queues(d, drop) ((void)0)
#define rtw_sec_write_cam(d, s, sta, key, type, idx) (last_write = (idx))
#define rtw_sec_clear_cam(d, s, idx) (last_clear = (idx))
#define rtw_dbg(...) ((void)0)
#define dev_kfree_skb_any(skb) (++free_count)
#define complete(c) record_wakeup()
#define rtw_coex_info_response(d, skb) ((void)0)
#define skb_queue_tail(q, skb) ((void)0)
#define ieee80211_queue_work(hw, work) ((void)0)

/* Exercise the actual report handlers with a controllable clock and PCI ring.
 * The status sink and free counter retain ownership evidence after callbacks. */
static unsigned long test_jiffies;
static struct sk_buff *last_completed;
static unsigned ack_count, noack_count;
static void rtw_tx_report_tx_status(struct rtw_dev *dev, struct sk_buff *skb, bool acked)
{
    last_completed = skb;
    if (acked) ++ack_count;
    else ++noack_count;
}

#undef jiffies
#define jiffies test_jiffies
#undef spin_lock_irqsave
#undef spin_unlock_irqrestore
#define spin_lock_irqsave(lock, flags) ((void)0)
#define spin_unlock_irqrestore(lock, flags) ((void)0)
#define mod_timer(timer, expires) ((void)0)
static int tx_error;
static unsigned int writes, kicks, rejected;
#define rtw_tx_pkt_info_update(...) ((void)0)
#define rtw_hci_tx_write(...) (++writes, tx_error)
#define rtw_hci_tx_kick_off(...) (++kicks)
#define ieee80211_free_txskb(...) (++rejected)
#undef rtw_err
#define rtw_err(...) ((void)0)
#include "audited_functions.inc"

/* Exercise the real PCI poll loop against completed descriptors. */
#define TEST_RX_SLOTS 4
static u8 dma_storage[TEST_RX_SLOTS + 1][RTK_PCI_RX_BUF_SIZE] __attribute__((aligned(8)));
static unsigned dma_calls, dma_fail_at, dma_live, dma_errors;
static void *test_dma_alloc(size_t size, dma_addr_t *dma)
{
    unsigned id = ++dma_calls;
    if (id == dma_fail_at || id > ARRAY_SIZE(dma_storage) || size > RTK_PCI_RX_BUF_SIZE)
        return NULL;
    *dma = id * 0x4000;
    dma_live |= BIT(id);
    return dma_storage[id - 1];
}
static void test_dma_free(size_t size, void *cpu, dma_addr_t dma)
{
    unsigned id = dma / 0x4000;
    if (!id || id > ARRAY_SIZE(dma_storage) || !(dma_live & BIT(id)) ||
        cpu != dma_storage[id - 1] ||
        size != (id == 1 ? TEST_RX_SLOTS * sizeof(struct rtw_pci_rx_buffer_desc) : RTK_PCI_RX_BUF_SIZE)) {
        dma_errors++;
        return;
    }
    dma_live &= ~BIT(id);
}
static struct sk_buff rx_packet;
static u8 rx_bytes[RTK_PCI_RX_BUF_SIZE];
static u32 rx_alloc_len, rx_available, rx_doorbell, data_deliveries, c2h_deliveries;
static bool rx_alloc_fails;
static struct sk_buff *test_rx_alloc(u32 size)
{
    rx_alloc_len = size;
    if (rx_alloc_fails || size > sizeof(rx_bytes)) return NULL;
    rx_packet = (struct sk_buff){.data = rx_bytes, .tail = rx_bytes, .end = rx_bytes + size};
    return &rx_packet;
}
static void test_decode(const struct rtw_rx_desc *d, struct rtw_rx_pkt_stat *s,
                        struct ieee80211_rx_status *status)
{
    *s = (struct rtw_rx_pkt_stat){.pkt_len = le32_get_bits(d->w0, RTW_RX_DESC_W0_PKT_LEN),
                                  .is_c2h = !!(d->w2 & RTW_RX_DESC_W2_C2H)};
    memset(status, 0, sizeof(*status));
}
#define dma_alloc_coherent(dev, size, handle, flags) test_dma_alloc(size, handle)
#define dma_free_coherent(dev, size, cpu, handle) test_dma_free(size, cpu, handle)
#define rtw_pci_get_hw_rx_ring_nr(d, p) (rx_available)
#define rtw_pci_dma_check(d, ring, idx) ((void)0)
#define rtw_rx_query_rx_desc(d, data, s, status) test_decode((const struct rtw_rx_desc *)(data), s, status)
#define dev_alloc_skb(size) test_rx_alloc(size)
#undef WARN_ONCE
#define WARN_ONCE(condition, ...) (condition)
#define rtw_fw_c2h_cmd_rx_irqsafe(d, offset, skb) (++c2h_deliveries)
#define rtw_update_rx_freq_for_invalid(...) ((void)0)
#define rtw_rx_stats(...) ((void)0)
#define ieee80211_rx_napi(...) (++data_deliveries)
#define rtw_write16(d, reg, val) (rx_doorbell = (val))
/* Reserved pages and firmware commands transfer ownership on PCI success. */
static struct sk_buff command_skb;
static struct sk_buff *command_alloc;
static unsigned command_kicks;
#define rtw_tx_write_data_h2c_get(...) command_alloc
#define rtw_tx_write_data_rsvd_page_get(...) command_alloc
#define rtw_pci_tx_write_data(...) tx_error
#define rtw_pci_tx_kick_off_queue(...) (++command_kicks)
#undef rtw_read8
#define rtw_read8(...) 0
#undef rtw_write8
#define rtw_write8(...) (++command_kicks)
#include "rx_ring.inc"

#undef rtw_fw_c2h_cmd_rx_irqsafe
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
static int check_rx_ring(void)
{
    static struct rtw_pci pci;
    static const struct rtw_chip_info chip = {.rx_pkt_desc_sz = sizeof(struct rtw_rx_desc)};
    struct rtw_pci_rx_ring *ring = &pci.rx_rings[RTW_RX_QUEUE_MPDU];
    const u8 stride = sizeof(struct rtw_pci_rx_buffer_desc);
    device.chip = &chip;
    for (unsigned fail = 1; fail <= TEST_RX_SLOTS + 1; fail++) {
        dma_calls = 0;
        dma_fail_at = fail;
        CHECK(rtw_pci_init_rx_ring(&device, ring, stride, TEST_RX_SLOTS) == -ENOMEM);
        CHECK(!dma_live && !dma_errors && !ring->r.head);
    }
    dma_calls = dma_fail_at = 0;
    CHECK(!rtw_pci_init_rx_ring(&device, ring, stride, TEST_RX_SLOTS));
    struct rtw_pci_rx_buffer_desc *bd = (struct rtw_pci_rx_buffer_desc *)ring->r.head;
    for (unsigned i = 0; i < TEST_RX_SLOTS; i++) {
        CHECK(bd[i].dma == ring->buf[i].dma && bd[i].buf_size == RTK_PCI_RX_BUF_SIZE);
        bd[i].total_pkt_size = 123;
    }

    /* Data frame crossing the ring boundary. Reused slot memory must not
     * alias the independently owned skb submitted to the network stack. */
    ring->r.rp = ring->r.wp = TEST_RX_SLOTS - 1;
    struct rtw_rx_desc *desc = (struct rtw_rx_desc *)ring->buf[ring->r.rp].data;
    desc->w0 = 1500;
    u8 *frame = (u8 *)(desc + 1);
    frame[0] = 0x08;
    frame[1499] = 0x42;
    rx_available = 1;
    CHECK(rtw_pci_rx_napi(&device, &pci, 0, 1) == 1);
    frame[1499] = 0;
    CHECK(rx_alloc_len == sizeof(*desc) + 1500 && rx_packet.len == 1500);
    CHECK(rx_packet.data[1499] == 0x42 && rx_doorbell == 0 && !bd[3].total_pkt_size);
    CHECK(data_deliveries == 1 && !c2h_deliveries);

    desc = (struct rtw_rx_desc *)ring->buf[0].data;
    desc->w0 = sizeof(struct rtw_c2h_cmd);
    desc->w2 = RTW_RX_DESC_W2_C2H;
    CHECK(!rtw_pci_rx_napi(&device, &pci, 0, 1));
    CHECK(c2h_deliveries == 1 && rx_alloc_len == sizeof(*desc) + sizeof(struct rtw_c2h_cmd));
    /* Invalid length followed by a valid frame with no destination skb. */
    ((struct rtw_rx_desc *)ring->buf[1].data)->w0 = RTK_PCI_RX_BUF_SIZE;
    ((struct rtw_rx_desc *)ring->buf[2].data)->w0 = 24;
    rx_alloc_fails = true;
    rx_available = 2;
    CHECK(!rtw_pci_rx_napi(&device, &pci, 0, 2));
    CHECK(rx_doorbell == 3 && data_deliveries == 1 && c2h_deliveries == 1);
    CHECK(!bd[1].total_pkt_size && !bd[2].total_pkt_size);
    rtw_pci_free_rx_ring(&device, ring);
    CHECK(!dma_live && !dma_errors && !ring->r.head);
    return 0;
}

static int check_rx_range(void)
{
    struct { struct rtw_rx_desc desc; u8 frame[24]; } sample = {};
    sample.desc.w0 = sizeof(sample.frame);
    CHECK(rtw_pci_rx_span_valid((const u8 *)&sample, sizeof(sample.desc), sizeof(sample)));
    CHECK(!rtw_pci_rx_span_valid((const u8 *)&sample, sizeof(sample.desc), sizeof(sample) - 1));
    sample.desc.w0 = 10;
    sample.frame[0] = 0xd4; /* ACK */
    CHECK(rtw_pci_rx_span_valid((const u8 *)&sample, sizeof(sample.desc), sizeof(sample)));
    sample.desc.w2 = RTW_RX_DESC_W2_C2H;
    sample.desc.w0 = sizeof(struct rtw_c2h_cmd);
    CHECK(rtw_pci_rx_span_valid((const u8 *)&sample, sizeof(sample.desc), sizeof(sample)));
    return 0;
}

static int check_cam(void)
{
    struct ieee80211_hw hw = {.priv = &device};
    struct ieee80211_key_conf key = {.cipher = WLAN_CIPHER_SUITE_CCMP,
                                     .flags = IEEE80211_KEY_FLAG_PAIRWISE};
    device.sec.total_cam_num = RTW_MAX_SEC_CAM_NUM;
    device.sec.cam_map[0] = ~0UL;
    CHECK(rtw_ops_set_key(&hw, SET_KEY, NULL, NULL, &key) == -ENOSPC);
    CHECK(last_write == -1);
    key.hw_key_idx = RTW_MAX_SEC_CAM_NUM - 1;
    CHECK(rtw_ops_set_key(&hw, DISABLE_KEY, NULL, NULL, &key) == 0);
    CHECK(last_clear == key.hw_key_idx);
    clear_bit(key.hw_key_idx, device.sec.cam_map);
    CHECK(rtw_ops_set_key(&hw, SET_KEY, NULL, NULL, &key) == 0);
    CHECK(last_write == last_clear && key.hw_key_idx == last_clear);
    return 0;
}

static int check_scan_result(void)
{
    u8 bytes[] = {C2H_SCAN_RESULT, 0, 42};
    struct sk_buff skb = {.data = bytes, .len = sizeof(bytes)};
    rtw_fw_c2h_cmd_rx_irqsafe(&device, 0, &skb);
    CHECK(wake_count == 1 && density_at_wakeup == 42 && free_count == 1);
    skb.len = sizeof(struct rtw_c2h_cmd);
    rtw_fw_c2h_cmd_rx_irqsafe(&device, 0, &skb);
    CHECK(wake_count == 1 && device.dm_info.scan_density == 42 && free_count == 2);
    return 0;
}
/* Only the queue decision is run here. The mbuf callbacks count ownership
 * transfers, and the checked-in release tests cover the TX path. */
struct test_entry { void *packet; u64 queuedUS; };
static unsigned discarded, _dataDropped, _dataDropExpired, _dataDropInvalidEntry, _dataDropUnreadable;
static unsigned reads, frees;
static bool copy_fails;
#define mbuf_freem(packet) (++frees)
#define mbuf_copydata(packet, offset, length, destination) (++reads, (int)copy_fails)
static bool accepted(struct test_entry entry, u64 now)
{
    do {
#define kickPending() ((void)0) /* This fixture only exercises the discard path. */
#include "audited_awdl.inc"
#undef kickPending
        return true;
    } while (false);
    return false;
}
static int check_awdl_accounting(void)
{
    static u8 dummy;
    struct test_entry entry = {.packet = &dummy, .queuedUS = 100};
    CHECK(accepted(entry, 1200100) && reads == 1 && frees == 0);
    CHECK(!accepted(entry, 1200101) && _dataDropExpired == 1 && reads == 1);
    CHECK(!accepted(entry, 99) && _dataDropInvalidEntry == 1 && reads == 1);
    copy_fails = true;
    CHECK(!accepted(entry, 101) && _dataDropUnreadable == 1 && reads == 2);
    entry.packet = NULL;
    CHECK(!accepted(entry, 101) && _dataDropInvalidEntry == 2 && reads == 2);
    CHECK(_dataDropped == 4 && discarded == 4 && frees == 3);
    return 0;
}
static struct rtw_tx_pkt_info request_report(struct sk_buff *packet)
{
    struct rtw_tx_pkt_info info = {};
    IEEE80211_SKB_CB(packet)->flags = IEEE80211_TX_CTL_REQ_TX_STATUS;
    rtw_tx_report_enable(&device, &info, packet);
    return info;
}

static void firmware_report(u8 sn, u8 status, bool v1)
{
    u8 bytes[sizeof(struct rtw_c2h_cmd) + 10] = {};
    struct sk_buff report = {.data = bytes, .len = sizeof(bytes)};
    struct rtw_c2h_cmd *cmd = (struct rtw_c2h_cmd *)bytes;
    cmd->payload[v1 ? 8 : 6] = sn;
    cmd->payload[v1 ? 9 : 0] = status;
    rtw_tx_report_handle(&device, &report, v1 ? C2H_CCX_TX_RPT + 1 : C2H_CCX_TX_RPT);
}

static int check_report_order(void)
{
    struct sk_buff first = {}, second = {};
    test_jiffies = 100;
    struct rtw_tx_pkt_info a = request_report(&first);
    struct rtw_tx_pkt_info b = request_report(&second);
    CHECK(a.report && b.report && a.sn != b.sn);
    firmware_report(a.sn, 0, true);
    firmware_report(a.sn, 0xc0, true); /* duplicate must not replace the ACK */
    firmware_report(b.sn + 4, 0, false); /* unissued */
    rtw_tx_report_enqueue(&device, &second, b.sn);
    firmware_report(b.sn, 0x40, false);
    CHECK(noack_count == 1 && last_completed == &second);
    rtw_tx_report_enqueue(&device, &first, a.sn);
    CHECK(ack_count == 1 && last_completed == &first);
    firmware_report(a.sn, 0, true);
    CHECK(!rtw88_tx_report_pending(&device) && !atomic_read(&device.tx_report.wait_depth));
    CHECK(atomic_read(&device.tx_report.diag_early_cached) == 1);
    return 0;
}

static int check_report_wrap(void)
{
    static struct sk_buff packets[66];
    struct rtw_tx_pkt_info request;
    struct rtw_tx_report *r = &device.tx_report;
    unsigned initial_free = free_count;
    test_jiffies += 1000;
    u8 first_tag = 0;
    for (unsigned i = 0; i < 64; ++i) {
        request = request_report(&packets[i]);
        CHECK(request.report);
        if (i == 0) first_tag = request.sn; /* ring still owns this skb */
        else rtw_tx_report_enqueue(&device, &packets[i], request.sn);
    }
    CHECK(rtw88_tx_report_pending(&device) == 64 && atomic_read(&r->wait_depth) == 63);
    CHECK(!request_report(&packets[64]).report);
    CHECK(!(IEEE80211_SKB_CB(&packets[64])->flags & IEEE80211_TX_CTL_REQ_TX_STATUS));
    test_jiffies += RTW_TX_PROBE_TIMEOUT;
    request = request_report(&packets[65]); /* no idle timer during this burst */
    CHECK(request.report && request.sn == first_tag && free_count == initial_free + 63);
    rtw_tx_report_enqueue(&device, &packets[0], first_tag); /* previous generation */
    CHECK(free_count == initial_free + 64 && !atomic_read(&r->wait_depth));
    rtw_tx_report_enqueue(&device, &packets[65], first_tag);
    firmware_report(first_tag, 0, true);
    CHECK(last_completed == &packets[65] && ack_count == 2 && noack_count == 1);
    return 0;
}

static int check_report_deadlines(void)
{
    struct sk_buff stalled = {}, queued = {};
    unsigned initial_free = free_count;
    test_jiffies += 1000;
    struct rtw_tx_pkt_info a = request_report(&stalled);
    firmware_report(a.sn, 0, true);
    test_jiffies += RTW_TX_PROBE_TIMEOUT;
    firmware_report(a.sn, 0x40, true);
    rtw_tx_report_enqueue(&device, &stalled, a.sn);
    CHECK(free_count == initial_free + 1 && !rtw88_tx_report_pending(&device));
    CHECK(atomic_read(&device.tx_report.diag_early_expired) == 1);
    struct rtw_tx_pkt_info b = request_report(&queued);
    rtw_tx_report_enqueue(&device, &queued, b.sn);
    rtw_tx_report_purge_timer(&device.tx_report.purge_timer);
    CHECK(atomic_read(&device.tx_report.wait_depth) == 1); /* fresh */
    rtw_tx_report_expire(&device, true); /* shutdown */
    CHECK(free_count == initial_free + 2 && !rtw88_tx_report_pending(&device));
    CHECK(ack_count == 2 && noack_count == 1);
    return 0;
}

static int check_report_load(void)
{
    static struct sk_buff packets[1500];
    struct rtw_tx_report *r = &device.tx_report;
    unsigned initial_free = free_count;
    test_jiffies += 1000;
    for (unsigned i = 0; i < ARRAY_SIZE(packets); ++i) {
        struct rtw_tx_pkt_info request = request_report(&packets[i]);
        CHECK(request.report);
        rtw_tx_report_enqueue(&device, &packets[i], request.sn);
        CHECK(atomic_read(&r->wait_depth) <= 32);
        test_jiffies += 16;
    }
    CHECK(free_count > initial_free + 1400);
    test_jiffies += RTW_TX_PROBE_TIMEOUT;
    rtw_tx_report_purge_timer(&r->purge_timer);
    CHECK(atomic_read(&r->wait_depth) == 0 && rtw88_tx_report_pending(&device) == 0);
    CHECK(free_count == initial_free + ARRAY_SIZE(packets));
    CHECK(ack_count == 2 && noack_count == 1);
    return 0;
}
int main(void)
{
    struct sk_buff skb = {0};
    struct ieee80211_tx_control ctl = {0};
    CHECK(rtw88_awdl_queue_skb(&device, &skb) == -ENODEV && rejected == 1 && !writes);
    set_bit(RTW_FLAG_RUNNING, device.flags);
    CHECK(!rtw88_awdl_queue_skb(&device, &skb) && writes == 1 && !kicks);
    tx_error = -ENOSPC;
    CHECK(rtw88_awdl_queue_skb(&device, &skb) == -ENOSPC && rejected == 2 && !kicks);
    rtw88_awdl_kick_tx(&device);
    CHECK(kicks == 1);
    CHECK(rtw_tx(&device, &ctl, &skb) == -ENOSPC);
    CHECK(writes == 3 && kicks == 1 && rejected == 3);
    tx_error = 0;
    CHECK(rtw_tx(&device, &ctl, &skb) == 0);
    CHECK(writes == 4 && kicks == 2 && rejected == 3);
    clear_bit(RTW_FLAG_RUNNING, device.flags);
    CHECK(rtw_tx(&device, &ctl, &skb) == -ENODEV);
    CHECK(writes == 4 && kicks == 2 && rejected == 4);

    u8 bytes[36] = {0};
    skb.data = bytes;
    for (unsigned ds=0; ds<=3; ++ds) {
        for (unsigned ht=0; ht<=1; ++ht) {
            struct ieee80211_hdr *h = (void *)bytes;
            h->frame_control = cpu_to_le16(0x88 | ds<<8 | ht<<15);
            unsigned off = ds==3 ? 30 : 24;
            CHECK(ieee80211_qos_offset(h->frame_control) == off);
            CHECK(ieee80211_get_hdrlen_from_skb(&skb) == off + 2 + 4*ht);
        }
    }
    int result = check_rx_ring();
    if (!result) result = check_rx_range();
    if (!result) result = check_cam();
    if (!result) result = check_scan_result();
    if (!result) result = check_awdl_accounting();
    if (!result) result = check_report_order();
    if (!result) result = check_report_wrap();
    if (!result) result = check_report_deadlines();
    if (!result) result = check_report_load();
    if (result) return result;

    unsigned before = free_count;
    CHECK(rtw_pci_write_data_h2c(&device, bytes, 16) == -ENOMEM);
    CHECK(rtw_pci_write_data_rsvd_page(&device, bytes, 16) == -ENOMEM);
    command_alloc = &command_skb;
    tx_error = -ENOSPC;
    CHECK(rtw_pci_write_data_h2c(&device, bytes, 16) == tx_error);
    tx_error = -EBUSY;
    CHECK(rtw_pci_write_data_rsvd_page(&device, bytes, 16) == tx_error);
    CHECK(free_count == before + 2 && command_kicks == 0);
    tx_error = 0;
    CHECK(rtw_pci_write_data_h2c(&device, bytes, 16) == 0);
    CHECK(rtw_pci_write_data_rsvd_page(&device, bytes, 16) == 0);
    CHECK(free_count == before + 2 && command_kicks == 2);
    return 0;
}
