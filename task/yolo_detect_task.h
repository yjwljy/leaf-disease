#pragma once

/**
 * @brief 拍照并调用本机 YOLO 服务一次，保存最新标注图。创建线程前需初始化 libcurl。
 * @param arg 非空 int 指针，指向主线程的状态变量，必须保持有效直到线程结束。
 *            拍照、识别和保存全部成功时写入 EXIT_SUCCESS，否则写入 EXIT_FAILURE。
 * @return NULL，任务状态通过 arg 写回。
 */
void *yolo_detect_task(void *arg);
