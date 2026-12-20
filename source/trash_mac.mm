#import <Foundation/Foundation.h>
#include <filesystem>

namespace ifap
{
    bool moveToTrash(const std::filesystem::path& path)
    {
        @autoreleasepool
        {
            auto url = [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:NO relativeToURL:nil];
            return [[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nullptr error:nullptr];
        }
    }
}
