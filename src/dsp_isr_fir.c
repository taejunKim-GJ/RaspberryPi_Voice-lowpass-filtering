#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/spinlock.h>
#include <linux/wait.h>

/* 파이썬이 자동 생성한 헤더 파일 포함 */
#include "fir_coeffs.h"

#define MODULE_NAME "dsp_isr_fir"
#define PERIOD_NS (1000000000ULL / SAMPLE_RATE)  // 샘플링 주파수에 맞춰 타이머 주기 자동 설정
#define RING_SIZE (1<<16) // 65536 samples

/* Ring Buffers and States */
static u16 in_ring[RING_SIZE];               
static u16 out_ring[RING_SIZE];              
static unsigned int in_head, in_tail;         
static unsigned int out_head, out_tail;       
static spinlock_t ring_lock;                  
static wait_queue_head_t in_wq, out_wq;      
static struct hrtimer dsp_timer;              

/* 탭 수(NUM_TAPS)도 파이썬 헤더에서 받아와서 자동 할당됨 */
static int32_t delay_line[NUM_TAPS] = {0};   

/* Ring Buffer Inline Helpers */
static inline unsigned int ring_mask(void) { return RING_SIZE - 1; }
static inline unsigned int ring_count(unsigned int head, unsigned int tail) { return (head - tail) & ring_mask(); }
static inline unsigned int ring_space(unsigned int head, unsigned int tail) { return (RING_SIZE - 1) - ring_count(head, tail); }

/* HRTimer Callback (ISR) */
static enum hrtimer_restart dsp_hrtimer_cb(struct hrtimer *timer) {
    u16 sample_in = 0;            
    bool have_sample = false;
    unsigned long flags;           
    int i;
    int64_t acc = 0;                   
    int32_t output_q15;            

    spin_lock_irqsave(&ring_lock, flags);
    if (ring_count(in_head, in_tail) > 0) {
        sample_in = in_ring[in_tail];              
        in_tail = (in_tail + 1) & ring_mask();     
        have_sample = true;
        wake_up_interruptible(&in_wq);             
    }
    spin_unlock_irqrestore(&ring_lock, flags);

    if (have_sample) {
        int32_t input_q15 = (int16_t)sample_in;  
        
        for (i = NUM_TAPS - 1; i > 0; i--) {
            delay_line[i] = delay_line[i-1];
        }
        delay_line[0] = input_q15;  
        
        /* filter_coeffs 배열은 fir_coeffs.h에 이미 선언되어 있음 */
        for (i = 0; i < NUM_TAPS; i++) {
            acc += (int64_t)filter_coeffs[i] * (int64_t)delay_line[i];
        }
        
        output_q15 = (int32_t)(acc >> 15);
        
        if (output_q15 > 32767) output_q15 = 32767;   
        if (output_q15 < -32768) output_q15 = -32768; 
        
        spin_lock_irqsave(&ring_lock, flags);
        if (ring_space(out_head, out_tail) > 0) {
            out_ring[out_head] = (u16)(int16_t)output_q15;           
            out_head = (out_head + 1) & ring_mask();   
            wake_up_interruptible(&out_wq);            
        }
        spin_unlock_irqrestore(&ring_lock, flags);
    }

    hrtimer_forward_now(&dsp_timer, ns_to_ktime(PERIOD_NS));
    return HRTIMER_RESTART;
}

/* User-Mode Write (Producer) */
static ssize_t dsp_in_write(struct file *file, const char __user *buf, size_t len, loff_t *ppos) {
    size_t bytes_copied = 0;
    if (len & 1) return -EINVAL;
    
    while (bytes_copied < len) {
        size_t want = min((size_t)512, len - bytes_copied);  
        u16 tmp[256];                                         
        size_t samples = want / 2;                           
        size_t i = 0;
        
        if (copy_from_user(tmp, buf + bytes_copied, want)) return -EFAULT;
        
        while (i < samples) {
            unsigned long flags;
            spin_lock_irqsave(&ring_lock, flags);
            if (ring_space(in_head, in_tail) == 0) {
                spin_unlock_irqrestore(&ring_lock, flags);
                if (wait_event_interruptible(in_wq, ring_space(in_head, in_tail) > 0)) return -EINTR;  
                continue;  
            }
            in_ring[in_head] = tmp[i];
            in_head = (in_head + 1) & ring_mask();
            spin_unlock_irqrestore(&ring_lock, flags);
            i++;
        }
        bytes_copied += want;
    }
    return bytes_copied;
}

/* User-Mode Read (Consumer) */
static ssize_t dsp_out_read(struct file *file, char __user *buf, size_t len, loff_t *ppos) {
    size_t bytes_copied = 0;
    if (len & 1) return -EINVAL;
    
    while (bytes_copied < len) {
        size_t want = min((size_t)512, len - bytes_copied);
        u16 tmp[256];
        size_t max_samples = want / 2;
        size_t got = 0;
        
        while (got < max_samples) {
            unsigned long flags;
            spin_lock_irqsave(&ring_lock, flags);
            if (ring_count(out_head, out_tail) == 0) {
                spin_unlock_irqrestore(&ring_lock, flags);
                if (bytes_copied > 0) goto done;
                if (wait_event_interruptible(out_wq, ring_count(out_head, out_tail) > 0)) return -EINTR;
                continue;
            }
            tmp[got] = out_ring[out_tail];
            out_tail = (out_tail + 1) & ring_mask();
            spin_unlock_irqrestore(&ring_lock, flags);
            got++;
        }
        if (copy_to_user(buf + bytes_copied, tmp, got * 2)) return -EFAULT;
        bytes_copied += got * 2;
    }
done:
    return bytes_copied;
}

/* Device Registration */
static const struct file_operations dsp_in_fops = { .owner = THIS_MODULE, .write = dsp_in_write };
static const struct file_operations dsp_out_fops = { .owner = THIS_MODULE, .read = dsp_out_read };
static struct miscdevice dsp_in_dev = { .minor = MISC_DYNAMIC_MINOR, .name = "dsp_in", .fops = &dsp_in_fops };
static struct miscdevice dsp_out_dev = { .minor = MISC_DYNAMIC_MINOR, .name = "dsp_out", .fops = &dsp_out_fops };

/* Module Init/Exit */
static int __init fir_isr_init(void) {
    int ret;
    spin_lock_init(&ring_lock);      
    init_waitqueue_head(&in_wq);     
    init_waitqueue_head(&out_wq);    
    
    if ((ret = misc_register(&dsp_in_dev))) return ret;
    if ((ret = misc_register(&dsp_out_dev))) { misc_deregister(&dsp_in_dev); return ret; }
    
    hrtimer_init(&dsp_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL_PINNED);
    dsp_timer.function = dsp_hrtimer_cb;
    hrtimer_start(&dsp_timer, ns_to_ktime(PERIOD_NS), HRTIMER_MODE_REL_PINNED);
    
    printk(KERN_INFO MODULE_NAME ": Loaded (Auto-generated Fs=%dHz, Fc=%dHz, %d-tap FIR)\n", SAMPLE_RATE, CUTOFF_HZ, NUM_TAPS);
    return 0;
}

static void __exit fir_isr_exit(void) {
    hrtimer_cancel(&dsp_timer);
    misc_deregister(&dsp_out_dev);
    misc_deregister(&dsp_in_dev);
    printk(KERN_INFO MODULE_NAME ": Unloaded\n");
}

module_init(fir_isr_init);
module_exit(fir_isr_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("FIR Filter with ISR - Q1.15 Fixed-Point (Auto-Generated)");
