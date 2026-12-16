#define _GNU_SOURCE
#define CL_TARGET_OPENCL_VERSION 120
#define CL_USE_DEPRECATED_OPENCL_1_2_APIS
#include <CL/cl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void fail_cl(const char *what, cl_int status)
{
    fprintf(stderr, "rusticl-smoke: %s failed with OpenCL error %d\n", what, status);
    exit(1);
}

static void get_string(cl_device_id device, cl_device_info key, char *buffer, size_t size)
{
    cl_int status = clGetDeviceInfo(device, key, size, buffer, NULL);
    if (status != CL_SUCCESS) fail_cl("clGetDeviceInfo", status);
    buffer[size - 1] = '\0';
}

int main(void)
{
    cl_uint platform_count = 0;
    cl_int status = clGetPlatformIDs(0, NULL, &platform_count);
    if (status != CL_SUCCESS || platform_count == 0) {
        fprintf(stderr, "rusticl-smoke: no OpenCL platforms (status=%d, count=%u)\n", status, platform_count);
        return 1;
    }

    cl_platform_id *platforms = calloc(platform_count, sizeof(*platforms));
    if (!platforms) return 2;
    status = clGetPlatformIDs(platform_count, platforms, NULL);
    if (status != CL_SUCCESS) fail_cl("clGetPlatformIDs", status);

    cl_platform_id platform = NULL;
    char platform_name[256] = {0};
    for (cl_uint i = 0; i < platform_count; ++i) {
        char name[sizeof(platform_name)] = {0};
        status = clGetPlatformInfo(platforms[i], CL_PLATFORM_NAME, sizeof(name), name, NULL);
        if (status == CL_SUCCESS && strcasestr(name, "rusticl")) {
            platform = platforms[i];
            memcpy(platform_name, name, sizeof(platform_name));
            break;
        }
    }
    free(platforms);
    if (!platform) {
        fprintf(stderr, "rusticl-smoke: Rusticl platform not found; refusing to pass via another ICD\n");
        return 1;
    }

    cl_uint device_count = 0;
    status = clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, 0, NULL, &device_count);
    if (status != CL_SUCCESS || device_count == 0) {
        fprintf(stderr, "rusticl-smoke: no GPU device on %s (status=%d, count=%u)\n", platform_name, status, device_count);
        return 1;
    }
    cl_device_id *devices = calloc(device_count, sizeof(*devices));
    if (!devices) return 2;
    status = clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, device_count, devices, NULL);
    if (status != CL_SUCCESS) fail_cl("clGetDeviceIDs", status);

    cl_device_id device = NULL;
    char device_name[256] = {0};
    cl_uint vendor_id = 0;
    for (cl_uint i = 0; i < device_count; ++i) {
        cl_uint candidate_vendor = 0;
        status = clGetDeviceInfo(devices[i], CL_DEVICE_VENDOR_ID, sizeof(candidate_vendor), &candidate_vendor, NULL);
        if (status != CL_SUCCESS) continue;
        if (candidate_vendor == 0x1002) {
            device = devices[i];
            vendor_id = candidate_vendor;
            get_string(device, CL_DEVICE_NAME, device_name, sizeof(device_name));
            break;
        }
    }
    free(devices);
    if (!device) {
        fprintf(stderr, "rusticl-smoke: no AMD GPU (vendor 0x1002) on Rusticl platform\n");
        return 1;
    }

    cl_context context = clCreateContext(NULL, 1, &device, NULL, NULL, &status);
    if (!context || status != CL_SUCCESS) fail_cl("clCreateContext", status);
    cl_command_queue queue = clCreateCommandQueue(context, device, 0, &status);
    if (!queue || status != CL_SUCCESS) fail_cl("clCreateCommandQueue", status);

    const char *source =
        "__kernel void vector_add(__global const int *a, __global const int *b, __global int *out) {"
        " size_t i = get_global_id(0); out[i] = a[i] + b[i]; }";
    cl_program program = clCreateProgramWithSource(context, 1, &source, NULL, &status);
    if (!program || status != CL_SUCCESS) fail_cl("clCreateProgramWithSource", status);
    status = clBuildProgram(program, 1, &device, "", NULL, NULL);
    if (status != CL_SUCCESS) {
        size_t log_size = 0;
        clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG, 0, NULL, &log_size);
        char *log = calloc(log_size + 1, 1);
        if (log && log_size) clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG, log_size, log, NULL);
        fprintf(stderr, "rusticl-smoke: kernel build failed (%d):\n%s\n", status, log ? log : "<no build log>");
        free(log);
        return 1;
    }
    cl_kernel kernel = clCreateKernel(program, "vector_add", &status);
    if (!kernel || status != CL_SUCCESS) fail_cl("clCreateKernel", status);

    enum { ELEMENTS = 256 };
    int a[ELEMENTS], b[ELEMENTS], output[ELEMENTS];
    for (int i = 0; i < ELEMENTS; ++i) { a[i] = i * 3; b[i] = 1000 - i; output[i] = 0; }
    cl_mem input_a = clCreateBuffer(context, CL_MEM_READ_ONLY, sizeof(a), NULL, &status);
    if (!input_a || status != CL_SUCCESS) fail_cl("clCreateBuffer(a)", status);
    cl_mem input_b = clCreateBuffer(context, CL_MEM_READ_ONLY, sizeof(b), NULL, &status);
    if (!input_b || status != CL_SUCCESS) fail_cl("clCreateBuffer(b)", status);
    cl_mem output_buffer = clCreateBuffer(context, CL_MEM_WRITE_ONLY, sizeof(output), NULL, &status);
    if (!output_buffer || status != CL_SUCCESS) fail_cl("clCreateBuffer(out)", status);
    status = clEnqueueWriteBuffer(queue, input_a, CL_TRUE, 0, sizeof(a), a, 0, NULL, NULL);
    if (status != CL_SUCCESS) fail_cl("clEnqueueWriteBuffer(a)", status);
    status = clEnqueueWriteBuffer(queue, input_b, CL_TRUE, 0, sizeof(b), b, 0, NULL, NULL);
    if (status != CL_SUCCESS) fail_cl("clEnqueueWriteBuffer(b)", status);
    status = clSetKernelArg(kernel, 0, sizeof(input_a), &input_a);
    if (status != CL_SUCCESS) fail_cl("clSetKernelArg(a)", status);
    status = clSetKernelArg(kernel, 1, sizeof(input_b), &input_b);
    if (status != CL_SUCCESS) fail_cl("clSetKernelArg(b)", status);
    status = clSetKernelArg(kernel, 2, sizeof(output_buffer), &output_buffer);
    if (status != CL_SUCCESS) fail_cl("clSetKernelArg(out)", status);
    size_t global_size = ELEMENTS;
    status = clEnqueueNDRangeKernel(queue, kernel, 1, NULL, &global_size, NULL, 0, NULL, NULL);
    if (status != CL_SUCCESS) fail_cl("clEnqueueNDRangeKernel", status);
    status = clEnqueueReadBuffer(queue, output_buffer, CL_TRUE, 0, sizeof(output), output, 0, NULL, NULL);
    if (status != CL_SUCCESS) fail_cl("clEnqueueReadBuffer", status);
    for (int i = 0; i < ELEMENTS; ++i) {
        if (output[i] != a[i] + b[i]) {
            fprintf(stderr, "rusticl-smoke: vector-add mismatch at %d: got %d expected %d\n", i, output[i], a[i] + b[i]);
            return 1;
        }
    }

    printf("PASS platform=%s device=%s vendor=0x%04x elements=%d\n", platform_name, device_name, vendor_id, ELEMENTS);
    clReleaseMemObject(output_buffer);
    clReleaseMemObject(input_b);
    clReleaseMemObject(input_a);
    clReleaseKernel(kernel);
    clReleaseProgram(program);
    clReleaseCommandQueue(queue);
    clReleaseContext(context);
    return 0;
}
