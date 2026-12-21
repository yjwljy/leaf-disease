// 主线程只负责初始化、创建线程、等待退出和释放公共资源。
#include "task/task_scheduler.h"
#include "task/yolo_detect_task.h"
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief 启动调度和识别两个线程，正常运行时持续等待。
 * @return 初始化或线程运行异常时返回 EXIT_FAILURE。
 */
int main(void)
{
    // ① 在线程启动前初始化 libcurl，确保任务可以直接上传图片。
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        fprintf(stderr, "libcurl 初始化失败\n");
        return EXIT_FAILURE;
    }

    // ② 先准备信号量和定时器，避免子线程启动时访问未初始化的资源。
    if (scheduler_init() < 0) {
        curl_global_cleanup();
        return EXIT_FAILURE;
    }

    // ③ 调度线程等待定时器，识别线程负责拍照和上传。
    pthread_t scheduler_thread, yolo_thread;
    int rc = pthread_create(&scheduler_thread, NULL, scheduler_run, NULL);
    if (rc != 0) {
        fprintf(stderr, "创建调度线程失败：%s\n", strerror(rc));
        goto cleanup;
    }

    rc = pthread_create(&yolo_thread, NULL, yolo_detect_task, NULL);
    if (rc != 0) {
        fprintf(stderr, "创建识别线程失败：%s\n", strerror(rc));
    } else {
        // ④ 正常运行时主线程阻塞在这里。只有等待或计时出错，识别线程才会返回。
        if (pthread_join(yolo_thread, NULL) != 0)
            return EXIT_FAILURE;
    }

    // ⑤ 识别线程未启动或已退出时，取消阻塞在 epoll_wait 的调度线程并等待回收。
    if (pthread_cancel(scheduler_thread) != 0 || pthread_join(scheduler_thread, NULL) != 0)
        return EXIT_FAILURE;

cleanup:
    scheduler_destroy();
    curl_global_cleanup();
    return EXIT_FAILURE;
}
