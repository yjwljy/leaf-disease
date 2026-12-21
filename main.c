// 程序入口：初始化公共资源，启动识别线程，等待任务完成后退出。
#include "task/yolo_detect_task.h"
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief 管理一次识别任务的线程和 HTTP 库生命周期。
 * @return 任务成功返回 0，初始化、线程管理或识别失败返回非零值。
 */
int main(void)
{
    // ① 在线程启动前初始化 libcurl，确保任务可以直接上传图片。
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        fprintf(stderr, "libcurl 初始化失败\n");
        return EXIT_FAILURE;
    }

    // ② rc 记录线程操作是否成功，task_status 由子线程写回识别结果状态。
    pthread_t yolo_thread;
    int task_status = EXIT_FAILURE;
    int rc = pthread_create(&yolo_thread, NULL, yolo_detect_task, &task_status);
    if (rc != 0) {
        fprintf(stderr, "创建识别线程失败：%s\n", strerror(rc));
        curl_global_cleanup();
        return EXIT_FAILURE;
    }

    // ③ 等待子线程结束后再读取 task_status，保证变量在子线程使用期间一直有效。
    rc = pthread_join(yolo_thread, NULL);
    if (rc != 0) {
        // 无法确认线程已停止，避免清理它可能仍在使用的 libcurl 资源。
        fprintf(stderr, "等待识别线程失败：%s\n", strerror(rc));
        return EXIT_FAILURE;
    }

    // ④ 所有 HTTP 请求均已结束，将任务状态返回给调用程序的终端。
    curl_global_cleanup();
    return task_status;
}
