#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define EXPECT(call, expected) do {                                          \
   const VkResult result = (call);                                           \
   if (result != (expected)) {                                               \
      fprintf(stderr, "FAIL line %d: %s = %d, expected %d\n",                 \
              __LINE__, #call, (int)result, (int)(expected));                \
      return EXIT_FAILURE;                                                   \
   }                                                                         \
} while (0)
#define OK(call) EXPECT(call, VK_SUCCESS)

int main(void)
{
   const VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .apiVersion = VK_API_VERSION_1_3,
   };
   const VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   VkInstance instance;
   OK(vkCreateInstance(&ici, NULL, &instance));
   uint32_t count = 1;
   VkPhysicalDevice gpu;
   OK(vkEnumeratePhysicalDevices(instance, &count, &gpu));
   if (count != 1)
      return EXIT_FAILURE;
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(gpu, &props);
   fprintf(stderr, "device=%s\n", props.deviceName);
   VkQueueFamilyProperties family;
   vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, &family);
   if (!count || !(family.queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
       props.apiVersion < VK_API_VERSION_1_3)
      return EXIT_FAILURE;

   const float priority = 1.0f;
   const VkDeviceQueueCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueCount = 1, .pQueuePriorities = &priority,
   };
   const VkPhysicalDeviceSynchronization2Features sync2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES,
      .synchronization2 = VK_TRUE,
   };
   const VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &sync2,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
   };
   VkDevice dev;
   OK(vkCreateDevice(gpu, &dci, NULL, &dev));
   VkQueue queue;
   vkGetDeviceQueue(dev, 0, 0, &queue);
   const VkEventCreateInfo eci = { .sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO };
   VkEvent ev;
   OK(vkCreateEvent(dev, &eci, NULL, &ev));
   EXPECT(vkGetEventStatus(dev, ev), VK_EVENT_RESET);

   enum { N = 4096 };
   const VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 2 * N,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
   };
   VkBuffer buf;
   OK(vkCreateBuffer(dev, &bci, NULL, &buf));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(dev, buf, &req);
   VkPhysicalDeviceMemoryProperties mem;
   vkGetPhysicalDeviceMemoryProperties(gpu, &mem);
   const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   uint32_t type = 0;
   while (type < mem.memoryTypeCount &&
          (!(req.memoryTypeBits & (1u << type)) ||
           (mem.memoryTypes[type].propertyFlags & want) != want))
      ++type;
   if (type == mem.memoryTypeCount)
      return EXIT_FAILURE;
   const VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size, .memoryTypeIndex = type,
   };
   VkDeviceMemory allocation;
   OK(vkAllocateMemory(dev, &mai, NULL, &allocation));
   OK(vkBindBufferMemory(dev, buf, allocation, 0));
   void *mapped;
   OK(vkMapMemory(dev, allocation, 0, VK_WHOLE_SIZE, 0, &mapped));
   uint8_t *bytes = mapped;

   const VkCommandPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
   };
   VkCommandPool pool;
   OK(vkCreateCommandPool(dev, &pci, NULL, &pool));
   const VkCommandBufferAllocateInfo cai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool, .commandBufferCount = 1,
   };
   VkCommandBuffer cmd;
   OK(vkAllocateCommandBuffers(dev, &cai, &cmd));
   const VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
   };
   OK(vkBeginCommandBuffer(cmd, &begin));
   VkMemoryBarrier2 barrier = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
      .srcAccessMask = VK_ACCESS_2_HOST_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT,
   };
   const VkDependencyInfo dep = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .memoryBarrierCount = 1, .pMemoryBarriers = &barrier,
   };
   vkCmdWaitEvents2(cmd, 1, &ev, &dep);
   const VkBufferCopy copy = { .dstOffset = N, .size = N };
   vkCmdCopyBuffer(cmd, buf, buf, 1, &copy);
   barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
   barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
   barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
   barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
   vkCmdPipelineBarrier2(cmd, &dep);
   OK(vkEndCommandBuffer(cmd));

   const VkSubmitInfo submit = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1, .pCommandBuffers = &cmd,
   };
   const VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
   VkFence fence;
   OK(vkCreateFence(dev, &fci, NULL, &fence));
   for (unsigned pass = 0; pass < 2; ++pass) {
      uint8_t expected[N];
      for (unsigned i = 0; i < N; ++i)
         expected[i] = (uint8_t)(i * 37 + i / 256 + pass * 109);
      memcpy(bytes, expected, N);
      memset(bytes + N, 0, N);
      OK(vkSetEvent(dev, ev));
      EXPECT(vkGetEventStatus(dev, ev), VK_EVENT_SET);
      OK(vkQueueSubmit(queue, 1, &submit, fence));
      OK(vkWaitForFences(dev, 1, &fence, VK_TRUE, 5000000000ULL));
      if (memcmp(bytes + N, expected, N)) {
         fprintf(stderr, "FAIL readback pass=%u\n", pass);
         return EXIT_FAILURE;
      }
      EXPECT(vkGetEventStatus(dev, ev), VK_EVENT_SET);
      OK(vkResetEvent(dev, ev));
      EXPECT(vkGetEventStatus(dev, ev), VK_EVENT_RESET);
      OK(vkResetFences(dev, 1, &fence));
   }

   vkDestroyFence(dev, fence, NULL);
   vkDestroyCommandPool(dev, pool, NULL);
   vkDestroyEvent(dev, ev, NULL);
   vkUnmapMemory(dev, allocation);
   vkDestroyBuffer(dev, buf, NULL);
   vkFreeMemory(dev, allocation, NULL);
   vkDestroyDevice(dev, NULL);
   vkDestroyInstance(instance, NULL);
   puts("PASS host-event: first set + reuse, 2 x 4096 bytes");
   return EXIT_SUCCESS;
}
