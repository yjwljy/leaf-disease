#pragma once
#include <stddef.h>

/**
 * @brief 用 multipart/form-data 同步上传一个文件，调用前由主程序初始化 libcurl。
 * @param url 请求地址
 * @param field 文件表单字段名
 * @param path 本地文件路径
 * @return HTTP 2xx 时返回完整响应字符串，由调用者 g_free()，否则返回 NULL。
 */
char *http_post_file(const char *url, const char *field, const char *path);

/**
 * @brief 将内存中的一张 JPEG 作为表单文件同步上传。调用前由主程序初始化 libcurl。
 * @param url 请求地址
 * @param field 文件表单字段名
 * @param data JPEG 首字节的地址，调用者持有并负责释放
 * @param size JPEG 实际字节数，不是缓冲区容量
 * @return HTTP 2xx 时返回完整响应字符串，由调用者 g_free()，否则返回 NULL。
 */
char *http_post_buffer(const char *url, const char *field,
                       const unsigned char *data, size_t size);
