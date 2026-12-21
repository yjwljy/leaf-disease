# 主程序、识别任务和三个功能模块
SRC = main.c task/task_scheduler.c task/yolo_detect_task.c camera/camera.c yolo/yolo.c http/http_client.c

# ① 编译调度线程和识别线程。头文件修改后也会重新编译。
leaf_detect: $(SRC) task/task_scheduler.h task/yolo_detect_task.h camera/camera.h yolo/yolo.h http/http_client.h Makefile
	gcc -Wall -Wextra -pthread $(SRC) -o leaf_detect $(shell pkg-config --cflags --libs libcurl libcjson glib-2.0)

# ② 在第一个终端启动 Python 服务端，工作目录中有 best.pt。
server:
	cd inference && ./venv/bin/python main.py

# ③ 在第二个终端启动定时识别，按 Ctrl+C 停止。
run: leaf_detect
	mkdir -p images
	./leaf_detect

# ④ 仅清理新旧编译产物，保留图片。
clean:
	rm -f leaf_detect detect_one camera_test

.PHONY: server run clean
