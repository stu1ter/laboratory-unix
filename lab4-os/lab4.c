#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/random.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/list.h>
#include <linux/delay.h>

#define MAX_ACTIVE 2
#define INITIAL_WORKS 3
#define MAX_STAGES 5
#define MAX_WORK_ITEMS 32

struct lab_work {
    struct work_struct work;
    unsigned int id;
    unsigned int stages;
    atomic_t completed;
    atomic_t cancelled;
    struct list_head node;
};

static struct workqueue_struct *lab_queue;
static LIST_HEAD(work_list);
static DEFINE_MUTEX(work_list_lock);
static atomic_t next_id = ATOMIC_INIT(0);
static atomic_t live_works = ATOMIC_INIT(0);

static void lab_work_handler(struct work_struct *work)
{
    struct lab_work *item = container_of(work, struct lab_work, work);
    unsigned int stage;

    pr_info("tsulab_workqueue: работа %u запущена (этапов=%u)\n",
            item->id, item->stages);

    for (stage = 0; stage < item->stages; ++stage) {
        if (atomic_read(&item->cancelled)) {
            pr_info("tsulab_workqueue: работа %u отменена на этапе %u/%u\n",
                    item->id, stage, item->stages);
            goto out;
        }

        pr_info("tsulab_workqueue: работа %u: этап %u/%u\n",
                item->id, stage + 1, item->stages);
        msleep_interruptible(1000);
        atomic_set(&item->completed, stage + 1);
    }

    pr_info("tsulab_workqueue: работа %u завершена\n", item->id);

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
    atomic_set(&item->completed, 0);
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
        pr_warn("tsulab_workqueue: слишком много активных работ, пропускаем работу %u\n",
                item->id);
        ret = -EBUSY;
        goto unlock;
    }

    atomic_inc(&live_works);
    list_add_tail(&item->node, &work_list);
    if (!queue_work(lab_queue, &item->work)) {
        pr_warn("tsulab_workqueue: не удалось поставить работу %u в очередь\n",
                item->id);
        list_del(&item->node);
        atomic_dec(&live_works);
        ret = -EINVAL;
    }

unlock:
    mutex_unlock(&work_list_lock);
    return ret;
}

static int __init lab_workqueue_init(void)
{
    int i;
    struct lab_work *item;
    int ret = 0;

    pr_info("tsulab_workqueue: загрузка модуля\n");

    lab_queue = alloc_workqueue("tsulab_queue", WQ_UNBOUND, MAX_ACTIVE);
    if (!lab_queue) {
        pr_err("tsulab_workqueue: не удалось создать очередь работ\n");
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
            kfree(item);
            goto fail_queue;
        }

        pr_info("tsulab_workqueue: работа %u поставлена в очередь (этапов=%u)\n",
                item->id, stages);
    }

    pr_info("tsulab_workqueue: модуль загружен, работы выполняются асинхронно\n");
    return 0;

fail_queue:
    flush_workqueue(lab_queue);
    destroy_workqueue(lab_queue);
    return ret;
}

static void __exit lab_workqueue_exit(void)
{
    struct lab_work *item, *tmp;

    pr_info("tsulab_workqueue: выгрузка модуля\n");

    flush_workqueue(lab_queue);
    mutex_lock(&work_list_lock);
    list_for_each_entry_safe(item, tmp, &work_list, node) {
        list_del(&item->node);
        pr_info("tsulab_workqueue: работа %u %s (пройдено=%u/%u)\n",
                item->id,
                atomic_read(&item->cancelled) ? "отменена" : "завершена",
                atomic_read(&item->completed), item->stages);
        kfree(item);
    }
    mutex_unlock(&work_list_lock);

    destroy_workqueue(lab_queue);
    lab_queue = NULL;

    pr_info("tsulab_workqueue: модуль выгружен, активных работ = %d\n",
            atomic_read(&live_works));
}

module_init(lab_workqueue_init);
module_exit(lab_workqueue_exit);

MODULE_LICENSE("GPL");
