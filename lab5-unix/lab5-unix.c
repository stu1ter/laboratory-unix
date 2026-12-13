#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/blkdev.h>
#include <linux/bio.h>
#include <linux/highmem.h>
#include <linux/version.h>

#define DEVICE_NAME "myzero"
#define DISK_SECTORS (1024 * 20)

static int major_num = 0;
static struct gendisk *my_disk = NULL;

static void my_submit_bio(struct bio *bio)
{
    struct bio_vec bvec;
    struct bvec_iter iter;

    if (bio_op(bio) != REQ_OP_READ) {
        bio_io_error(bio);
        return;
    }

    bio_for_each_segment(bvec, bio, iter) {
        void *buf = bvec_kmap_local(&bvec);
        memset(buf, 0, bvec.bv_len);
        kunmap_local(buf);
    }

    bio_endio(bio);
}

static const struct block_device_operations my_fops = {
    .owner      = THIS_MODULE,
    .submit_bio = my_submit_bio,
};

static int __init my_zero_init(void)
{
    int err;

    major_num = register_blkdev(0, DEVICE_NAME);
    if (major_num < 0)
        return major_num;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 9, 0)
    my_disk = blk_alloc_disk(NULL, NUMA_NO_NODE);
#else
    my_disk = blk_alloc_disk(NUMA_NO_NODE);
#endif
    if (IS_ERR(my_disk)) {
        err = PTR_ERR(my_disk);
        unregister_blkdev(major_num, DEVICE_NAME);
        return err;
    }

    my_disk->major = major_num;
    my_disk->first_minor = 0;
    my_disk->minors = 1;
    my_disk->flags |= GENHD_FL_NO_PART;
    my_disk->fops = &my_fops;
    snprintf(my_disk->disk_name, DISK_NAME_LEN, DEVICE_NAME);

    set_capacity(my_disk, DISK_SECTORS);

    err = add_disk(my_disk);
    if (err) {
        put_disk(my_disk);
        unregister_blkdev(major_num, DEVICE_NAME);
        return err;
    }

    pr_info("myblkzero: модуль загружен (major=%d)\n", major_num);
    return 0;
}

static void __exit my_zero_exit(void)
{
    del_gendisk(my_disk);
    put_disk(my_disk);
    unregister_blkdev(major_num, DEVICE_NAME);
    pr_info("myblkzero: модуль выгружен\n");
}

module_init(my_zero_init);
module_exit(my_zero_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Student");
MODULE_DESCRIPTION("Simple /dev/zero block device simulator");
