#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

template <typename T, std::size_t BlockSize = 100>
class PoolAllocator
{
    struct Pool
    {
        std::size_t alignment;
        std::size_t slot_size;
        std::size_t header_size;
        void* chunks_head = nullptr;
        void** free_list_head = nullptr;

        Pool(std::size_t elem_size, std::size_t elem_align)
        {
            // Выравнивание должно быть степенью двойки и не меньше alignof(void*)
            alignment = std::max(elem_align, alignof(void*));
            assert((alignment & (alignment - 1)) == 0);

            // Размер ячейки не может быть меньше sizeof(void*) и должен быть кратен alignment
            std::size_t raw_size = std::max(elem_size, sizeof(void*));
            slot_size = (raw_size + alignment - 1) & ~(alignment - 1);
            assert(slot_size >= sizeof(void*));
            assert(slot_size % alignment == 0);

            // Заголовок чанка хранит указатель на предыдущий чанк и выровнен по alignment
            header_size = (sizeof(void*) + alignment - 1) & ~(alignment - 1);
        }

        ~Pool()
        {
            void* curr = chunks_head;
            while (curr != nullptr)
            {
                void* next = *static_cast<void**>(curr);
                ::operator delete(curr, std::align_val_t{alignment});
                curr = next;
            }
            chunks_head = nullptr;
            free_list_head = nullptr;
        }

        void allocate_chunk()
        {
            std::size_t total_bytes = header_size + BlockSize * slot_size;
            void* chunk = ::operator new(total_bytes, std::align_val_t{alignment});

            // Привязываем новый чанк к списку чанков для последующего освобождения
            *static_cast<void**>(chunk) = chunks_head;
            chunks_head = chunk;

            // Нарезаем область после заголовка в интрузивный список свободных ячеек
            std::uintptr_t start_addr = reinterpret_cast<std::uintptr_t>(chunk) + header_size;
            std::uintptr_t end_addr = start_addr + BlockSize * slot_size;

            for (std::size_t i = 0; i < BlockSize; ++i)
            {
                std::uintptr_t curr_addr = start_addr + i * slot_size;
                std::uintptr_t next_addr = curr_addr + slot_size;
                void** curr_slot = reinterpret_cast<void**>(curr_addr);

                if (next_addr >= end_addr)
                {
                    *curr_slot = reinterpret_cast<void*>(free_list_head);
                }
                else
                {
                    *curr_slot = reinterpret_cast<void*>(next_addr);
                }
            }

            free_list_head = reinterpret_cast<void**>(start_addr);
        }

        void* get_element()
        {
            if (free_list_head == nullptr)
            {
                allocate_chunk();
            }

            void* block = reinterpret_cast<void*>(free_list_head);
            free_list_head = static_cast<void**>(*free_list_head);
            return block;
        }

        void free_element(void* block) noexcept
        {
            if (block == nullptr)
            {
                return;
            }

            void** returned_slot = reinterpret_cast<void**>(block);
            *returned_slot = reinterpret_cast<void*>(free_list_head);
            free_list_head = returned_slot;
        }
    };

    std::shared_ptr<Pool> pool_;

    template <typename U, std::size_t B>
    friend class PoolAllocator;

public:
    using value_type = T;
    using propagate_on_container_copy_assignment = std::true_type;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;

    PoolAllocator()
        : pool_(std::make_shared<Pool>(sizeof(T), alignof(T)))
    {}

    template <typename U>
    PoolAllocator(const PoolAllocator<U, BlockSize>&)
        : pool_(std::make_shared<Pool>(sizeof(T), alignof(T)))
    {}

    PoolAllocator(const PoolAllocator&) noexcept = default;
    PoolAllocator& operator=(const PoolAllocator&) noexcept = default;

    template <typename U>
    struct rebind
    {
        using other = PoolAllocator<U, BlockSize>;
    };

    [[nodiscard]] T* allocate(std::size_t n)
    {
        if (n == 0)
        {
            return nullptr;
        }

        if (n == 1)
        {
            return static_cast<T*>(pool_->get_element());
        }

        return static_cast<T*>(::operator new(n * sizeof(T), std::align_val_t{alignof(T)}));
    }

    void deallocate(T* p, std::size_t n) noexcept
    {
        if (p == nullptr)
        {
            return;
        }

        if (n == 1)
        {
            pool_->free_element(p);
        }
        else
        {
            ::operator delete(p, std::align_val_t{alignof(T)});
        }
    }

    bool operator==(const PoolAllocator& other) const noexcept
    {
        return pool_ == other.pool_;
    }

    template <typename U>
    bool operator==(const PoolAllocator<U, BlockSize>&) const noexcept
    {
        return false;
    }

    template <typename U>
    bool operator!=(const PoolAllocator<U, BlockSize>& other) const noexcept
    {
        return !(*this == other);
    }
};

template <typename K, typename V, std::size_t BlockSize = 100>
using MyUnorderedMap = std::unordered_map<
    K,
    V,
    std::hash<K>,
    std::equal_to<K>,
    PoolAllocator<std::pair<const K, V>, BlockSize>
>;

template <typename K, std::size_t BlockSize = 100>
using MyUnorderedSet = std::unordered_set<
    K,
    std::hash<K>,
    std::equal_to<K>,
    PoolAllocator<K, BlockSize>
>;