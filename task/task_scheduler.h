#pragma once

// 同一个任务编号同时索引信号量、定时器和 epoll 事件。TASK_COUNT 始终放最后。
typedef enum {
    TASK_YOLO,    // 摄像头拍照和病害识别
    TASK_COUNT    // 已实现的任务数量，不是可调度的任务
} TaskId;

/* 调度器核心功能，由主线程初始化、启动和清理。 */

/**
 * @brief 创建 epoll、任务信号量和单次定时器。
 * @return 成功返回 0，失败清理已申请的资源并返回 -1。
 */
int scheduler_init(void);

/**
 * @brief 调度线程入口，等待定时器到期并通知对应工作线程。
 * @param arg 未使用，传 NULL。
 * @return 正常运行时持续等待，调度故障时结束进程。
 */
void *scheduler_run(void *arg);

/** @brief 释放调度资源，调用前确保所有使用资源的线程均已结束。 */
void scheduler_destroy(void);

/* 工作线程调用接口。 */

/**
 * @brief 阻塞等待一次执行机会。
 * @param id 当前任务编号
 * @return 成功返回 0，失败返回 -1。
 */
int task_wait(TaskId id);

/**
 * @brief 本轮任务结束后启动单次倒计时。
 * @param id 当前任务编号
 * @param seconds 等待秒数，必须大于 0
 * @return 成功返回 0，失败返回 -1。
 */
int task_start_timer(TaskId id, unsigned int seconds);
