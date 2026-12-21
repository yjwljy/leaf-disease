// 调度线程只负责等待和通知。摄像头采集、HTTP 上传都在工作线程中完成。
#include "task_scheduler.h"
#include <errno.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <unistd.h>

/* ================= 调度器资源 ================= */
static int epoll_fd = -1;
static int timer_fd[TASK_COUNT];
static sem_t task_sem[TASK_COUNT];
static int ready_count;       // 已成功初始化的信号量数量，初始化中途失败也能安全清理

static int watch_fd(int fd, TaskId id);

/* ================= 调度器核心功能 ================= */

/**
 * @brief 创建 epoll 和每个任务的信号量、定时器。
 * @return 成功返回 0，任一步失败返回 -1。
 */
int scheduler_init(void)
{
    // ① 所有任务共享一个 epoll 实例。
    epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (epoll_fd < 0)
        goto fail;

    for (int id = 0; id < TASK_COUNT; id++) {
        // ② 第二个参数 0 表示同一进程内的线程共享。YOLO 初值为 1，首次无需等待。
        if (sem_init(&task_sem[id], 0, id == TASK_YOLO ? 1 : 0) < 0)
            goto fail;
        ready_count++;

        // ③ 创建后暂不计时。使用单调时钟，修改系统日期不会改变倒计时。
        timer_fd[id] = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
        if (timer_fd[id] < 0 || watch_fd(timer_fd[id], id) < 0)
            goto fail;
    }

    return 0;

fail:
    perror("初始化任务调度器");
    scheduler_destroy();
    return -1;
}

/**
 * @brief 调度线程只负责等待定时器、读取到期次数、通知任务。
 * @param arg 未使用，创建线程时传 NULL。
 * @return 正常情况下持续阻塞等待。调度器故障时以失败状态结束进程。
 */
void *scheduler_run(void *arg)
{
    (void)arg;
    struct epoll_event event;

    while (1) {
        // ① 每次取一个就绪事件。没有定时器到期时，线程睡眠，不占用 CPU 轮询。
        if (epoll_wait(epoll_fd, &event, 1, -1) < 0) {
            if (errno == EINTR)
                continue;
            perror("epoll_wait");
            break;
        }

        // ② 注册时保存的是任务编号，用它找到对应的定时器，读走到期次数。
        TaskId id = event.data.u32;
        uint64_t count;
        if (read(timer_fd[id], &count, sizeof(count)) < 0) {
            if (errno == EINTR)
                continue;
            perror("读取任务定时器");
            break;
        }

        // ③ 单次定时器到期只通知一次。工作线程负责识别并重新计时。
        if (sem_post(&task_sem[id]) < 0) {
            perror("通知工作线程");
            break;
        }
    }

    // 调度器失效后无法继续唤醒任务，避免程序看似运行却永远不再拍照。
    exit(EXIT_FAILURE);
}

/** @brief 线程结束后关闭描述符，销毁已初始化的信号量。 */
void scheduler_destroy(void)
{
    for (int id = 0; id < ready_count; id++) {
        if (timer_fd[id] >= 0)
            close(timer_fd[id]);
        sem_destroy(&task_sem[id]);
    }
    if (epoll_fd >= 0)
        close(epoll_fd);
    ready_count = 0;
    epoll_fd = -1;
}

/* ================= 工作线程调用接口 ================= */

/**
 * @brief 工作线程等待一次执行机会，被无关信号中断时继续等待。
 * @param id 当前线程负责的任务编号
 * @return 0 获得一次执行机会，-1 编号错误或等待失败。
 */
int task_wait(TaskId id)
{
    if ((unsigned)id >= TASK_COUNT)
        return -1;
    while (sem_wait(&task_sem[id]) < 0) {
        if (errno == EINTR)
            continue;
        perror("等待任务信号量");
        return -1;
    }
    return 0;
}

/**
 * @brief 从调用时刻开始计时，只触发一次，避免识别期间重复积累通知。
 * @param id 任务编号
 * @param seconds 距下一次执行的秒数
 * @return 0 设置成功，-1 参数错误或系统调用失败。
 */
int task_start_timer(TaskId id, unsigned int seconds)
{
    if ((unsigned)id >= TASK_COUNT || seconds == 0)
        return -1;

    // it_value 决定首次到期时间，it_interval 保持为 0 表示不自动重复。
    struct itimerspec timer = {0};
    timer.it_value.tv_sec = seconds;
    if (timerfd_settime(timer_fd[id], 0, &timer, NULL) < 0) {
        perror("启动任务定时器");
        return -1;
    }
    return 0;
}

/* ================= 内部辅助函数 ================= */

/**
 * @brief 将一个可读事件加入 epoll，事件发生时取回注册时保存的编号。
 * @param fd 要监听的定时器描述符
 * @param id 任务编号，供调度线程找到对应的信号量。
 * @return 成功返回 0，失败返回 -1。
 */
static int watch_fd(int fd, TaskId id)
{
    struct epoll_event ev = {0};
    ev.events = EPOLLIN;
    ev.data.u32 = id;
    return epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev);
}
