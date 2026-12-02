// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
/* Exercise the production PCI TX ring against in-memory DMA. */
#include "main.h"
#include "rtw88_pci_ring.h"
#include "tx.h"

extern int printf(const char *, ...);
static int lock_depth, maps, unmaps, map_fails, coherent_live, bad, freed;
static u8 storage[2][RTK_BEQ_TX_DESC_NUM * RTK_PCI_TX_SLOT_SIZE] __attribute__((aligned(4096)));
static bool slots_fail;
IORecursiveLock *IORecursiveLockAlloc(void) { return NULL; }
void IORecursiveLockLock(IORecursiveLock *l) { (void)l; }
void IORecursiveLockUnlock(IORecursiveLock *l) { (void)l; }
static void *t_alloc(size_t n, dma_addr_t *dma)
{
    int i = n > RTK_BEQ_TX_DESC_NUM * 64;
    if (i && slots_fail) return NULL;
    coherent_live += i + 1;
    *dma = 0x100000 * (i + 1);
    return storage[i];
}
static void t_free(size_t n, void *p) { int i = n > RTK_BEQ_TX_DESC_NUM * 64; if (p != storage[i]) ++bad; coherent_live -= i + 1; }
static dma_addr_t t_map(void) { if (map_fails) return 0; if (!lock_depth) ++bad; ++maps; return 0x900000; }
static bool t_is_slot(struct sk_buff *skb) { return skb->rtw_tx_dma_slot; }

#undef dma_alloc_coherent
#undef dma_free_coherent
#undef dma_map_single
#undef dma_unmap_single
#undef dma_mapping_error
#undef spin_lock_bh
#undef spin_unlock_bh
#undef dev_kfree_skb_any
#undef rtw_err
#define rtw_err(...) ((void)0)
#define dma_alloc_coherent(dev, n, dma, gfp) t_alloc(n, dma)
#define dma_free_coherent(dev, n, p, dma) t_free(n, p)
#define dma_map_single(...) t_map()
#define dma_unmap_single(...) (++unmaps)
#define dma_mapping_error(dev, dma) (!(dma))
#define spin_lock_bh(l) (++lock_depth)
#define spin_unlock_bh(l) (--lock_depth)
#define dev_kfree_skb_any(skb) (++freed)
#define rtw_pci_get_tx_qsel(skb, q) 0
#define rtw_tx_fill_tx_desc(d, info, skb) ((void)(lock_depth == 1 || ++bad), (skb)->data[0] = 0xd5)
#include "tx_ring.inc"

#define CHECK(e) do { if (!(e)) return __LINE__; } while (0)
static u8 priv[sizeof(struct rtw_dev) + sizeof(struct rtw_pci)] __attribute__((aligned(16)));
static u8 bytes[4096];
static struct sk_buff frames[RTK_BEQ_TX_DESC_NUM];
static struct sk_buff *frame(unsigned i, u32 len)
{
    frames[i] = (struct sk_buff){.head = bytes, .data = bytes + 64, .tail = bytes + 64 + len, .end = bytes + sizeof(bytes), .len = len};
    memset(bytes, (int)i + 1, sizeof(bytes));
    return &frames[i];
}

static int run(void)
{
    static const struct rtw_chip_info chip = {.tx_pkt_desc_sz = 48, .tx_buf_desc_sz = 16};
    struct rtw_dev *dev = (struct rtw_dev *)priv;
    struct rtw_pci *pci = (struct rtw_pci *)dev->priv;
    struct rtw_pci_tx_ring *ring = &pci->tx_rings[RTW_TX_QUEUE_BE];
    struct rtw_tx_pkt_info info = {0};
    static struct pci_dev pdev;
    dev->chip = &chip; pci->pdev = &pdev; dev->dev = &pdev.dev;

    CHECK(!rtw_pci_init_tx_ring(dev, ring, 16, RTK_BEQ_TX_DESC_NUM) && ring->slots == storage[1]);
    for (unsigned i = 0; i < RTK_BEQ_TX_DESC_NUM - 1; i++) {
        u32 len = i == 7 ? 3000 : 1534;
        struct sk_buff *skb = frame(i, len);
        info.sn = (u8)i;
        CHECK(!rtw_pci_tx_write_data(dev, &info, skb, RTW_TX_QUEUE_BE));
        CHECK(!lock_depth && ring->r.wp == i + 1 && skb->len == len + 48);
        struct rtw_pci_tx_buffer_desc *bd = (void *)(ring->r.head + i * 16);
        dma_addr_t want = i == 7 ? 0x900000 : 0x200000 + i * RTK_PCI_TX_SLOT_SIZE;
        CHECK(bd[0].dma == want && bd[1].dma == want + 48 && bd[1].buf_size == len);
        CHECK(bd[0].psb_len == (len + 48 - 1) / 128 + 1 && t_is_slot(skb) == (i != 7));
        u8 *slot = ring->slots + i * RTK_PCI_TX_SLOT_SIZE;
        if (i != 7)
            CHECK(slot[0] == 0xd5 && slot[48] == (u8)(i + 1) && slot[48 + len - 1] == (u8)(i + 1));
        /* Private data must survive beside control.sta and the list links. */
        struct rtw_pci_tx_data *td = rtw_pci_get_tx_data(skb);
        CHECK(td->sn == (u8)i && td->dma == want);
    }
    CHECK(maps == 1);
    CHECK(rtw_pci_tx_write_data(dev, &info, frame(255, 100), RTW_TX_QUEUE_BE) == -ENOSPC && !lock_depth);
    CHECK(frames[255].len == 100 && ring->queue.qlen == RTK_BEQ_TX_DESC_NUM - 1);

    /* Freeing unmaps only the one mapped frame; the ring returns its slots. */
    rtw_pci_free_tx_ring(dev, ring);
    CHECK(unmaps == 1 && freed == RTK_BEQ_TX_DESC_NUM - 1 && !coherent_live && !bad && !ring->slots);

    /* Without slots every frame is mapped; a failed map leaves the ring alone. */
    slots_fail = true; maps = unmaps = freed = 0;
    CHECK(!rtw_pci_init_tx_ring(dev, ring, 16, RTK_BEQ_TX_DESC_NUM) && !ring->slots);
    CHECK(!rtw_pci_tx_write_data(dev, &info, frame(0, 200), RTW_TX_QUEUE_BE) && maps == 1 && !lock_depth);
    map_fails = 1;
    CHECK(rtw_pci_tx_write_data(dev, &info, frame(1, 200), RTW_TX_QUEUE_BE) == -EBUSY);
    CHECK(!lock_depth && ring->r.wp == 1 && ring->queue.qlen == 1);
    rtw_pci_free_tx_ring(dev, ring);
    CHECK(unmaps == 1 && !coherent_live && !bad);

    /* Other rings keep the mapping path; the beacon ring replaces its page. */
    slots_fail = false; map_fails = 0; maps = unmaps = freed = 0;
    ring = &pci->tx_rings[RTW_TX_QUEUE_BCN];
    CHECK(!rtw_pci_init_tx_ring(dev, ring, 16, 1) && !ring->slots);
    CHECK(!rtw_pci_tx_write_data(dev, &info, frame(0, 200), RTW_TX_QUEUE_BCN));
    CHECK(!rtw_pci_tx_write_data(dev, &info, frame(1, 200), RTW_TX_QUEUE_BCN));
    CHECK(maps == 2 && unmaps == 1 && freed == 1 && ring->queue.qlen == 1 && ring->r.wp == 0 && !lock_depth);
    rtw_pci_free_tx_ring(dev, ring);
    CHECK(unmaps == 2 && !coherent_live && !bad);
    return 0;
}

int main(void)
{
    int line = run();
    if (line) printf("test_wifi_speed.c:%d failed\n", line);
    return line != 0;
}
