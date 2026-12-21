// camera.c：通过 V4L2 采集一张 MJPEG 图片，把独立的内存副本交给调用者。
#include "camera.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <linux/videodev2.h>

#define BUFFER_COUNT 3   // 向驱动申请三个缓冲区，供摄像头轮流填充
#define WAIT_MS 3000     // 等待单帧的最长时间，单位为毫秒
#define SKIP_FRAMES 3    // 略过启动时的前三帧，给自动曝光留一点时间

typedef struct {
    unsigned char *data;  // mmap 映射到用户空间的地址
    size_t length;        // 映射长度，用于检查边界和解除映射
} CameraBuffer;

/**
 * @brief 向驱动请求指定的分辨率和 MJPEG 格式，核对实际协商结果。
 * @param fd 摄像头描述符
 * @return 0 表示驱动接受设置，-1 表示设置失败或格式不匹配。
 */
static int camera_set_format(int fd)
{
    // ① 填写期望的采集参数。
    struct v4l2_format format = {0};
    format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    format.fmt.pix.width = CAMERA_WIDTH;
    format.fmt.pix.height = CAMERA_HEIGHT;
    format.fmt.pix.pixelformat = CAMERA_FORMAT;
    format.fmt.pix.field = V4L2_FIELD_ANY;

    // ② 驱动可以调整参数，因此成功返回后还要检查它填回的值。
    if (ioctl(fd, VIDIOC_S_FMT, &format) < 0) {
        perror("设置摄像头格式 VIDIOC_S_FMT");
        return -1;
    }
    if (format.fmt.pix.pixelformat != CAMERA_FORMAT ||
        format.fmt.pix.width != CAMERA_WIDTH || format.fmt.pix.height != CAMERA_HEIGHT) {
        fprintf(stderr, "驱动返回的格式与请求的 %ux%u MJPG 不符\n",
                (unsigned)CAMERA_WIDTH, (unsigned)CAMERA_HEIGHT);
        return -1;
    }
    return 0;
}

/**
 * @brief 申请驱动缓冲区，逐个映射并交给摄像头写入。
 * @param fd 摄像头描述符
 * @param buffers 存储映射地址和长度的数组，调用者统一解除映射
 * @return 成功返回实际可用的缓冲区个数，失败返回 -1。
 */
static int camera_prepare_buffers(int fd, CameraBuffer buffers[])
{
    // ① 申请用于流式采集的缓冲区，驱动会把实际数量写回 count。
    struct v4l2_requestbuffers request = {0};
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    request.memory = V4L2_MEMORY_MMAP;
    request.count = BUFFER_COUNT;
    if (ioctl(fd, VIDIOC_REQBUFS, &request) < 0) {
        perror("申请缓冲区 VIDIOC_REQBUFS");
        return -1;
    }
    if (request.count == 0 || request.count > BUFFER_COUNT) {
        fprintf(stderr, "驱动返回的缓冲区数量超出支持范围：%u\n", request.count);
        return -1;
    }

    for (unsigned int i = 0; i < request.count; i++) {
        // ② 按编号查询每块缓冲区的长度和映射偏移量。
        struct v4l2_buffer buf = {0};
        buf.type = request.type;
        buf.memory = request.memory;
        buf.index = i;
        if (ioctl(fd, VIDIOC_QUERYBUF, &buf) < 0) {
            perror("查询缓冲区 VIDIOC_QUERYBUF");
            return -1;
        }

        // ③ 建立映射后立即记录，后续步骤失败时也能逐块释放。
        void *address = mmap(NULL, buf.length, PROT_READ | PROT_WRITE,
                             MAP_SHARED, fd, buf.m.offset);
        if (address == MAP_FAILED) {
            perror("映射摄像头缓冲区 mmap");
            return -1;
        }
        buffers[i].data = address;
        buffers[i].length = buf.length;

        // ④ 入队后由驱动持有，等 DQBUF 取出后才能读取。
        if (ioctl(fd, VIDIOC_QBUF, &buf) < 0) {
            perror("缓冲区入队 VIDIOC_QBUF");
            return -1;
        }
    }
    return (int)request.count;
}

/**
 * @brief 等待图像，跳过启动帧，将有效 JPEG 复制到应用程序自己的内存。
 * @param fd 已启动视频流的摄像头描述符
 * @param buffers 已映射的驱动缓冲区
 * @param count 有效缓冲区数量
 * @param image 输出图片
 * @return 0 成功，超时、设备异常或无法取得有效帧时返回 -1。
 */
static int camera_read_image(int fd, const CameraBuffer buffers[],
                             unsigned int count, CameraImage *image)
{
    struct pollfd camera = {.fd = fd, .events = POLLIN};

    // ① 略过启动帧后最多再试五帧，避免数据持续损坏时无限循环。
    int skipped = 0;
    for (int attempt = 0; attempt < SKIP_FRAMES + 5; attempt++) {
        int ready = poll(&camera, 1, WAIT_MS);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            perror("等待摄像头 poll");
            return -1;
        }
        if (ready == 0 || !(camera.revents & POLLIN)) {
            fprintf(stderr, "摄像头等待超时或设备异常\n");
            return -1;
        }

        // ② 驱动通过 index 告诉我们哪一块已经写好，bytesused 是实际图片长度。
        struct v4l2_buffer buf = {0};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        if (ioctl(fd, VIDIOC_DQBUF, &buf) < 0) {
            if (errno == EAGAIN || errno == EINTR)
                continue;
            perror("取出图片 VIDIOC_DQBUF");
            return -1;
        }
        if (buf.index >= count || buf.bytesused > buffers[buf.index].length) {
            fprintf(stderr, "驱动返回的缓冲区编号或数据长度越界\n");
            return -1;
        }

        // ③ 检查 JPEG 起始标记，跳过启动帧、驱动标记损坏的帧及空帧。
        const unsigned char *data = buffers[buf.index].data;
        if (skipped >= SKIP_FRAMES && !(buf.flags & V4L2_BUF_FLAG_ERROR) &&
            buf.bytesused >= 4 && data[0] == 0xff && data[1] == 0xd8) {
            // ④ 只复制有效字节。稍后 munmap 会使原映射地址失效。
            image->data = malloc(buf.bytesused);
            if (!image->data) {
                perror("分配图片内存");
                return -1;
            }
            memcpy(image->data, data, buf.bytesused);
            image->size = buf.bytesused;
            image->width = CAMERA_WIDTH;
            image->height = CAMERA_HEIGHT;
            return 0;  // 单次采集结束，外层用 STREAMOFF 停止整个队列。
        }

        skipped++;
        // ⑤ 跳过的帧要重新入队，否则缓冲区用完后摄像头就无法继续采集。
        if (ioctl(fd, VIDIOC_QBUF, &buf) < 0) {
            perror("归还缓冲区 VIDIOC_QBUF");
            return -1;
        }
    }
    fprintf(stderr, "未取得有效的 JPEG 帧\n");
    return -1;
}

/**
 * @brief 完成一次拍照，返回时摄像头已关闭，图片仍保存在应用层内存。
 * @param image 调用者提供的空图片结构体
 * @return 0 成功，-1 失败。成功后由调用者执行 camera_image_free()。
 */
int camera_capture(CameraImage *image)
{
    // ① 防止覆盖调用者尚未释放的图片。非阻塞打开，等待时间交给 poll 控制。
    if (!image || image->data)
        return -1;

    int fd = open(CAMERA_PATH, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        perror("打开 " CAMERA_PATH);
        return -1;
    }

    // ② 设置采集格式，建立驱动缓冲区与用户空间之间的映射。
    CameraBuffer buffers[BUFFER_COUNT] = {0};
    int result = -1;
    if (camera_set_format(fd) < 0)
        goto cleanup;

    int count = camera_prepare_buffers(fd, buffers);
    if (count < 0)
        goto cleanup;

    // ③ 开启视频流，取一张图片。
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd, VIDIOC_STREAMON, &type) < 0) {
        perror("开始采集 VIDIOC_STREAMON");
        goto cleanup;
    }
    result = camera_read_image(fd, buffers, count, image);

    // ④ 取图失败也要停止视频流。
    if (ioctl(fd, VIDIOC_STREAMOFF, &type) < 0) {
        perror("停止采集 VIDIOC_STREAMOFF");
        result = -1;
    }

cleanup:
    // ⑤ 逐块解除已建立的映射，关闭设备。失败时回收可能已复制的图片。
    for (int i = 0; i < BUFFER_COUNT; i++) {
        if (buffers[i].length && munmap(buffers[i].data, buffers[i].length) < 0) {
            perror("解除摄像头映射");
            result = -1;
        }
    }
    if (close(fd) < 0) {
        perror("关闭摄像头");
        result = -1;
    }
    if (result < 0)
        camera_image_free(image);
    return result;
}

/**
 * @brief 将内存中的 JPEG 原样写入文件，完整写入后再替换上一张照片。
 * @param path 目标文件路径
 * @param image 摄像头采集的图片，数据由调用者持有
 * @return 成功返回 0，参数无效或保存失败返回 -1。
 */
int camera_save_image(const char *path, const CameraImage *image)
{
    // ① 检查文件名、图片地址和有效字节数。
    if (!path || !*path || !image || !image->data || !image->size) {
        fprintf(stderr, "保存失败：路径或图片数据为空\n");
        return -1;
    }

    // ② 在目标目录创建临时文件，防止写到一半时覆盖上一张完整的照片。
    size_t length = strlen(path) + sizeof(".XXXXXX");
    char *temp_path = malloc(length);
    if (!temp_path) {
        perror("分配临时文件名");
        return -1;
    }
    snprintf(temp_path, length, "%s.XXXXXX", path);
    int fd = mkstemp(temp_path);
    if (fd < 0) {
        perror("创建临时图片");
        free(temp_path);
        return -1;
    }

    // ③ 把已打开的描述符交给文件流管理，按实际图片长度写入二进制数据。
    int result = -1;
    FILE *file = fdopen(fd, "wb");
    if (!file) {
        perror("打开图片文件流");
        close(fd);
        goto cleanup;
    }
    size_t written = fwrite(image->data, 1, image->size, file);

    // ④ fclose 会刷新缓冲区并关闭描述符，写入和关闭都成功才更新目标文件。
    if (fclose(file) != 0 || written != image->size) {
        fprintf(stderr, "图片写入失败：%s\n", path);
        goto cleanup;
    }
    if (rename(temp_path, path) < 0) {
        perror("更新图片文件");
        goto cleanup;
    }
    result = 0;

cleanup:
    // ⑤ 保存失败时清除临时文件，图片内存仍留给调用者使用。
    if (result < 0)
        unlink(temp_path);
    free(temp_path);
    return result;
}

/**
 * @brief 释放应用层 JPEG 副本并清零，便于下一次拍摄复用结构体。
 * @param image 已初始化的图片结构体地址
 */
void camera_image_free(CameraImage *image)
{
    if (image) {
        free(image->data);
        *image = (CameraImage){0};
    }
}
