#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/random.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/delay.h>

#define MODULE_NAME "tsulab_workqueue"
#define QUEUE_NAME "tsulab_queue"
#define MAX_ACTIVE 2
#define INITIAL_WORKS 3
#define MAX_STAGES 5
#define MAX_WORK_ITEMS 32

struct lab_work {
    struct work_struct work;
    unsigned int id;
    unsigned int stages;
    unsigned int completed;
    atomic_t cancelled;
    struct list_head node;
};

static struct workqueue_struct *lab_queue;
static LIST_HEAD(work_list);
static DEFINE_MUTEX(work_list_lock);
static atomic_t next_id = ATOMIC_INIT(0);
static atomic_t live_works = ATOMIC_INIT(0);
static struct proc_dir_entry *proc_entry;

static void lab_work_handler(struct work_struct *work)
{
    struct lab_work *item = container_of(work, struct lab_work, work);
    unsigned int stage;

    pr_info("%s: work %u started (stages=%u)\n", MODULE_NAME, item->id, item->stages);

    for (stage = 0; stage < item->stages; ++stage) {
        if (atomic_read(&item->cancelled)) {
            pr_info("%s: work %u cancelled at stage %u/%u\n", MODULE_NAME, item->id, stage, item->stages);
            goto out;
        }

        pr_info("%s: work %u: stage %u/%u\n", MODULE_NAME, item->id, stage + 1, item->stages);
        msleep_interruptible(1000);
        item->completed = stage + 1;
    }

    pr_info("%s: work %u finished\n", MODULE_NAME, item->id);

out:
    atomic_dec(&live_works);
}

static struct lab_work *lab_work_alloc(unsigned int stages)
{
    struct lab_work *item;

    item = kzalloc(sizeof(*item), GFP_KERNEL);
    if (!item)
        return NULL;

    item->id = atomic_inc_return(&next_id);
    item->stages = stages;
    item->completed = 0;
    atomic_set(&item->cancelled, 0);
    INIT_WORK(&item->work, lab_work_handler);
    INIT_LIST_HEAD(&item->node);

    return item;
}

static int lab_work_queue(struct lab_work *item)
{
    int ret = 0;

    mutex_lock(&work_list_lock);

    if (atomic_read(&live_works) >= MAX_WORK_ITEMS) {
        pr_warn("%s: too many live works, dropping work %u\n", MODULE_NAME, item->id);
        ret = -EBUSY;
        goto unlock;
    }

    atomic_inc(&live_works);
    list_add_tail(&item->node, &work_list);
    if (!queue_work(lab_queue, &item->work)) {
        pr_warn("%s: queue_work failed for work %u\n", MODULE_NAME, item->id);
        list_del(&item->node);
        atomic_dec(&live_works);
        ret = -EINVAL;
    }

unlock:
    mutex_unlock(&work_list_lock);
    return ret;
}

static void lab_work_free(struct lab_work *item)
{
    kfree(item);
}

static ssize_t tsulab_proc_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
    struct lab_work *item;
    char *kbuf;
    int len = 0;
    int ret;

    kbuf = kzalloc(PAGE_SIZE, GFP_KERNEL);
    if (!kbuf)
        return -ENOMEM;

    len += scnprintf(kbuf + len, PAGE_SIZE - len,
                     "tsulab: live works = %d\n",
                     atomic_read(&live_works));

    mutex_lock(&work_list_lock);
    list_for_each_entry(item, &work_list, node) {
        len += scnprintf(kbuf + len, PAGE_SIZE - len,
                         "  work %u: stages=%u completed=%u cancelled=%d\n",
                         item->id, item->stages, item->completed,
                         atomic_read(&item->cancelled));
    }
    mutex_unlock(&work_list_lock);

    ret = simple_read_from_buffer(buf, count, ppos, kbuf, len);
    kfree(kbuf);
    return ret;
}

static ssize_t tsulab_proc_write(struct file *file, const char __user *buf,
                                 size_t count, loff_t *ppos)
{
    char cmd[32];
    unsigned int stages;
    struct lab_work *item;
    int ret;

    if (count >= sizeof(cmd))
        return -EINVAL;

    if (copy_from_user(cmd, buf, count))
        return -EFAULT;
    cmd[count] = '\0';

    if (sscanf(cmd, "start %u", &stages) == 1) {
        if (stages == 0 || stages > MAX_STAGES)
            return -EINVAL;

        item = lab_work_alloc(stages);
        if (!item)
            return -ENOMEM;

        ret = lab_work_queue(item);
        if (ret) {
            lab_work_free(item);
            return ret;
        }
        pr_info("%s: work %u queued via /proc (stages=%u)\n", MODULE_NAME, item->id, stages);
        return count;
    }

    return -EINVAL;
}

static const struct proc_ops tsulab_proc_ops = {
    .proc_read  = tsulab_proc_read,
    .proc_write = tsulab_proc_write,
};

static int __init lab_workqueue_init(void)
{
    int i;
    struct lab_work *item;
    int ret = 0;

    pr_info("%s: loading\n", MODULE_NAME);

    lab_queue = alloc_workqueue(QUEUE_NAME, WQ_UNBOUND, MAX_ACTIVE);
    if (!lab_queue) {
        pr_err("%s: alloc_workqueue failed\n", MODULE_NAME);
        return -ENOMEM;
    }

    for (i = 0; i < INITIAL_WORKS; ++i) {
        unsigned int stages = 1 + (get_random_u32() % MAX_STAGES);

        item = lab_work_alloc(stages);
        if (!item) {
            ret = -ENOMEM;
            goto fail_queue;
        }

        ret = lab_work_queue(item);
        if (ret) {
            lab_work_free(item);
            goto fail_queue;
        }

        pr_info("%s: queued work %u with %u stages\n", MODULE_NAME, item->id, stages);
    }

    proc_entry = proc_create("tsulab", 0644, NULL, &tsulab_proc_ops);
    if (!proc_entry) {
        pr_warn("%s: cannot create /proc/tsulab (continuing)\n", MODULE_NAME);
        proc_entry = NULL;
    }

    pr_info("%s: loaded, works are running asynchronously\n", MODULE_NAME);
    return 0;

fail_queue:
    flush_workqueue(lab_queue);
    destroy_workqueue(lab_queue);
    return ret;
}

static void __exit lab_workqueue_exit(void)
{
    struct lab_work *item, *tmp;

    pr_info("%s: unloading\n", MODULE_NAME);

    if (proc_entry) {
        proc_remove(proc_entry);
        proc_entry = NULL;
    }

    flush_workqueue(lab_queue);
    mutex_lock(&work_list_lock);
    list_for_each_entry_safe(item, tmp, &work_list, node) {
        list_del(&item->node);
        pr_info("%s: work %u %s (completed=%u/%u)\n",
                MODULE_NAME, item->id,
                atomic_read(&item->cancelled) ? "cancelled" : "finished",
                item->completed, item->stages);
        lab_work_free(item);
    }
    mutex_unlock(&work_list_lock);

    destroy_workqueue(lab_queue);
    lab_queue = NULL;

    pr_info("%s: unloaded, live works = %d\n", MODULE_NAME, atomic_read(&live_works));
}

module_init(lab_workqueue_init);
module_exit(lab_workqueue_exit);

MODULE_LICENSE("GPL");
