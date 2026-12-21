// YOLO 任务：拍摄原图 → 内存上传 → 显示结果 → 保存最新标注图。
#include "yolo_detect_task.h"
#include "task_scheduler.h"
#include "../camera/camera.h"
#include "../yolo/yolo.h"
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>

/**
 * @brief 将服务端返回的 Base64 标注图还原成 JPEG，成功写完后替换上一张。
 * @param base64 识别结果中的标注图字符串，仍由 YoloResult 管理。
 * @return 保存成功返回 0，图片数据异常或写文件失败返回 -1。
 */
static int save_detected_image(const char *base64)
{
    // ① 解码得到一块独立的内存。JPEG 可能含有 0 字节，长度由解码函数给出。
    gsize size = 0;
    guchar *data = g_base64_decode(base64, &size);
    int status = -1;

    // ② 检查 JPEG 起止标记，避免明显截断的响应覆盖上一张图片。
    if (!data || size < 4 || data[0] != 0xff || data[1] != 0xd8 ||
        data[size - 2] != 0xff || data[size - 1] != 0xd9) {
        fprintf(stderr, "标注图缺少 JPEG 起止标记\n");
    } else {
        // ③ 复用现有的临时文件写入和替换逻辑。这里只借用解码后的地址，不再复制图片。
        CameraImage detected = {.data = data, .size = size};
        const char *path = "images/detected-latest.jpg";
        status = camera_save_image(path, &detected);
        if (status == 0)
            printf("标注图已保存到 %s\n", path);
    }

    // ④ 解码内存由 GLib 分配，保存结束后用 g_free 释放一次即可。
    g_free(data);
    return status;
}

/**
 * @brief 采集一张 JPEG，在内存中提交给本机 YOLO 服务，只保存返回的标注图。
 * @return 拍照、识别和保存都完成时返回 0，任一步失败返回非零值。
 */
static int detect_once(void)
{
    // ① 每次识别单独管理原图和结果，用完后在本次调用中释放。
    CameraImage image = {0};
    YoloResult result = {0};
    int status = EXIT_FAILURE;

    // ② 拍照函数返回时摄像头已关闭，原图副本仍可使用。
    if (camera_capture(&image) < 0)
        goto cleanup;

    // ③ 从末尾略过摄像头的填充字节，只上传到 JPEG 结束标记 FF D9 为止。
    size_t size = image.size;
    while (size >= 2 && (image.data[size - 2] != 0xff || image.data[size - 1] != 0xd9))
        size--;
    if (size < 2) {
        fprintf(stderr, "原图缺少 JPEG 结束标记，取消识别\n");
        goto cleanup;
    }
    printf("拍照成功：%u × %u，%zu 字节\n", image.width, image.height, size);

    // ④ 直接传入原图地址和有效长度，同步等待 YOLO 返回，无需先保存原图。
    if (yolo_detect_buffer(image.data, size, &result) < 0) {
        fprintf(stderr, "识别失败，请检查本机 YOLO 服务和上方错误信息\n");
        goto cleanup;
    }

    // ⑤ 当前服务没有检测框时会返回零分，不能据此认定叶片健康。
    if (result.confidence == 0)
        puts("未获得有效检测结果，无法判断是否健康");
    else
        printf("类别：%s，置信度：%.2f%%\n", result.disease, result.confidence * 100);

    // ⑥ 标注图还在 result 中，先保存，再释放识别结果。
    if (save_detected_image(result.image_base64) == 0)
        status = EXIT_SUCCESS;

cleanup:
    // ⑦ 成功和失败共用清理出口，避免中途返回时漏掉原图或标注图。
    yolo_result_free(&result);
    camera_image_free(&image);
    return status;
}

// 每轮结束后等待一小时。单独编译测试时可用 -DYOLO_DELAY_SECONDS=10 缩短间隔。
#ifndef YOLO_DELAY_SECONDS
#define YOLO_DELAY_SECONDS 3600
#endif

/**
 * @brief 等待通知、执行一次识别、重新计时。一次拍照或识别失败不影响下一轮。
 * @param arg 未使用，传 NULL。
 * @return 仅在等待或计时失败时返回 NULL，主线程随后清理调度资源。
 */
void *yolo_detect_task(void *arg)
{
    (void)arg;

    // ① 初始信号量为 1，首次直接通过。后续等待调度线程的 sem_post。
    while (task_wait(TASK_YOLO) == 0) {
        // ② 单次拍照或识别失败仍安排下一轮。
        if (detect_once() != EXIT_SUCCESS)
            fprintf(stderr, "本轮识别失败\n");

        // ③ 本轮资源释放后再开始计时，拍照和推理耗时不计入这一小时。
        if (task_start_timer(TASK_YOLO, YOLO_DELAY_SECONDS) < 0)
            break;

        printf("本轮结束，%u 秒后再次识别\n", (unsigned)YOLO_DELAY_SECONDS);
        fflush(stdout);
    }
    return NULL;
}
