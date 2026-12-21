#pragma once

/**
 * @brief 启动时立即识别，以后每轮完成再等一小时。需先初始化 libcurl 和调度器。
 * @param arg 未使用，传 NULL。
 * @return 等待或设置定时器失败时返回 NULL，单次识别失败仍继续调度。
 */
void *yolo_detect_task(void *arg);
