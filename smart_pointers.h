// Solution folder: https://gitlab.manytask.org/mipt-cpp/students-2025-spring/samoilov.av/-/tree/65e8f4f1aa729b45926453ee954c6471624618dd/smart_pointers
// Job link: https://gitlab.manytask.org/mipt-cpp/students-2025-spring/samoilov.av/-/jobs/946469

#pragma once

#include <cstddef>
#include <exception>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

template <typename T>
class EnableSharedFromThis;

class ControlBlockBase {
    size_t strong_refs_ = 1;
    size_t weak_refs_ = 1;

protected:
    virtual void dispose_object() = 0;
    virtual void deallocate_self() = 0;

public:
    ControlBlockBase() = default;
    virtual ~ControlBlockBase() = default;

    void increment_strong() {
        ++strong_refs_;
    }

    void decrement_strong() {
        if (--strong_refs_ == 0) {
            dispose_object();
            decrement_weak();
        }
    }

    void increment_weak() {
        ++weak_refs_;
    }

    void decrement_weak() {
        if (--weak_refs_ == 0) {
            deallocate_self();
        }
    }

    size_t use_count() const {
        return strong_refs_;
    }
};

template <typename T, typename Deleter, typename Alloc>
class ControlBlockPtr final : public ControlBlockBase {
    [[no_unique_address]] Deleter deleter_;
    [[no_unique_address]] Alloc alloc_;
    T* stored_ptr_;

public:
    ControlBlockPtr(T* ptr, Deleter deleter, Alloc alloc)
        : deleter_(std::move(deleter)),
          alloc_(std::move(alloc)),
          stored_ptr_(ptr) {
    }

private:
    void dispose_object() override {
        deleter_(stored_ptr_);
    }

    void deallocate_self() override {
        using ControlBlockAllocTraits =
            typename std::allocator_traits<Alloc>::template rebind_traits<ControlBlockPtr>;
        using ControlBlockAlloc = typename ControlBlockAllocTraits::allocator_type;

        ControlBlockAlloc control_block_alloc(alloc_);
        this->~ControlBlockPtr();
        ControlBlockAllocTraits::deallocate(control_block_alloc, this, 1);
    }
};

template <typename T, typename Alloc>
class ControlBlockMakeShared final : public ControlBlockBase {
    [[no_unique_address]] Alloc alloc_;
    alignas(T) std::byte object_storage_[sizeof(T)];

    void dispose_object() override {
        std::allocator_traits<Alloc>::destroy(alloc_, get_object_ptr());
    }

    void deallocate_self() override {
        using ControlBlockAllocTraits =
            typename std::allocator_traits<Alloc>::template rebind_traits<ControlBlockMakeShared>;
        using ControlBlockAlloc = typename ControlBlockAllocTraits::allocator_type;

        ControlBlockAlloc control_block_alloc(alloc_);
        this->~ControlBlockMakeShared();
        ControlBlockAllocTraits::deallocate(control_block_alloc, this, 1);
    }

public:
    template <typename... Args>
    ControlBlockMakeShared(Alloc alloc, Args&&... args)
        : alloc_(std::move(alloc)) {
        std::allocator_traits<Alloc>::construct(alloc_, get_object_ptr(),
                                                std::forward<Args>(args)...);
    }

    ~ControlBlockMakeShared() override = default;

    T* get_object_ptr() {
        return reinterpret_cast<T*>(&object_storage_);
    }
};

template <typename T>
class SharedPtr {
public:
    SharedPtr() noexcept
        : stored_ptr_(nullptr),
          control_block_(nullptr) {
    }

    SharedPtr(std::nullptr_t) noexcept
        : SharedPtr() {
    }

    template <typename Type>
        requires std::is_convertible_v<Type*, T*>
    explicit SharedPtr(Type* stored_ptr)
        : SharedPtr(stored_ptr, std::default_delete<Type>(), std::allocator<Type>()) {
    }

    template <typename Type, typename Deleter>
        requires std::is_convertible_v<Type*, T*> && std::is_invocable_v<Deleter, Type*>
    SharedPtr(Type* stored_ptr, Deleter deleter)
        : SharedPtr(stored_ptr, std::move(deleter), std::allocator<Type>()) {
    }

    template <typename Type, typename Deleter, typename Alloc>
        requires std::is_convertible_v<Type*, T*> && std::is_invocable_v<Deleter, Type*>
    SharedPtr(Type* stored_ptr, Deleter deleter, Alloc allocator)
        : stored_ptr_(stored_ptr),
          control_block_(nullptr) {
        if (stored_ptr) {
            using ControlBlockType = ControlBlockPtr<Type, Deleter, Alloc>;
            using ControlBlockTraits =
                typename std::allocator_traits<Alloc>::template rebind_traits<ControlBlockType>;
            using ControlBlockAlloc = typename ControlBlockTraits::allocator_type;

            ControlBlockAlloc control_block_alloc(allocator);
            ControlBlockType* block = ControlBlockTraits::allocate(control_block_alloc, 1);
            try {
                std::construct_at(block, stored_ptr, std::move(deleter), allocator);
                control_block_ = block;
                try_enable_shared();
            } catch (...) {
                ControlBlockTraits::deallocate(control_block_alloc, block, 1);
                deleter(stored_ptr);
                throw;
            }
        }
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    SharedPtr(const SharedPtr<U>& other) noexcept
        : stored_ptr_(other.stored_ptr_),
          control_block_(other.control_block_) {
        if (control_block_) {
            control_block_->increment_strong();
        }
    }

    template <typename U, typename V>
        requires std::is_convertible_v<V*, T*>
    SharedPtr(const SharedPtr<U>& other, V* ptr) noexcept
        : stored_ptr_(ptr),
          control_block_(other.control_block_) {
        if (control_block_) {
            control_block_->increment_strong();
        }
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    SharedPtr(SharedPtr<U>&& other) noexcept
        : stored_ptr_(std::exchange(other.stored_ptr_, nullptr)),
          control_block_(std::exchange(other.control_block_, nullptr)) {
    }

    SharedPtr(const SharedPtr& other) noexcept
        : stored_ptr_(other.stored_ptr_),
          control_block_(other.control_block_) {
        if (control_block_) {
            control_block_->increment_strong();
        }
    }

    SharedPtr(SharedPtr&& other) noexcept
        : stored_ptr_(std::exchange(other.stored_ptr_, nullptr)),
          control_block_(std::exchange(other.control_block_, nullptr)) {
    }

    ~SharedPtr() {
        if (control_block_) {
            control_block_->decrement_strong();
        }
    }

    SharedPtr& operator=(const SharedPtr& other) noexcept {
        if (this != &other) {
            SharedPtr(other).swap(*this);
        }
        return *this;
    }

    SharedPtr& operator=(SharedPtr&& other) noexcept {
        SharedPtr(std::move(other)).swap(*this);
        return *this;
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    SharedPtr& operator=(const SharedPtr<U>& other) noexcept {
        SharedPtr(other).swap(*this);
        return *this;
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    SharedPtr& operator=(SharedPtr<U>&& other) noexcept {
        SharedPtr(std::move(other)).swap(*this);
        return *this;
    }

    void reset() noexcept {
        SharedPtr().swap(*this);
    }

    template <typename Type>
        requires std::is_convertible_v<Type*, T*>
    void reset(Type* ptr) {
        SharedPtr(ptr).swap(*this);
    }

    void swap(SharedPtr& other) noexcept {
        std::swap(stored_ptr_, other.stored_ptr_);
        std::swap(control_block_, other.control_block_);
    }

    T* get() const noexcept {
        return stored_ptr_;
    }
    T& operator*() const noexcept {
        return *stored_ptr_;
    }
    T* operator->() const noexcept {
        return stored_ptr_;
    }
    size_t use_count() const noexcept {
        return control_block_ ? control_block_->use_count() : 0;
    }
    explicit operator bool() const noexcept {
        return stored_ptr_ != nullptr;
    }

private:
    template <typename U>
    friend class SharedPtr;
    template <typename U>
    friend class WeakPtr;
    template <typename U, typename Alloc, typename... Args>
    friend SharedPtr<U> allocateShared(const Alloc&, Args&&...);

    SharedPtr(T* stored_ptr, ControlBlockBase* control_block) noexcept
        : stored_ptr_(stored_ptr),
          control_block_(control_block) {
        try_enable_shared();
    }

    void try_enable_shared() {
        if (stored_ptr_) {
            if constexpr (std::is_base_of_v<EnableSharedFromThis<T>, T>) {
                static_cast<EnableSharedFromThis<T>*>(stored_ptr_)->weak_this_ = *this;
            }
        }
    }

    T* stored_ptr_;
    ControlBlockBase* control_block_;
};

template <typename T>
class WeakPtr {
public:
    WeakPtr() noexcept
        : stored_ptr_(nullptr),
          control_block_(nullptr) {
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    WeakPtr(const SharedPtr<U>& ptr) noexcept
        : stored_ptr_(ptr.stored_ptr_),
          control_block_(ptr.control_block_) {
        if (control_block_) {
            control_block_->increment_weak();
        }
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    WeakPtr(const WeakPtr<U>& other) noexcept
        : stored_ptr_(other.stored_ptr_),
          control_block_(other.control_block_) {
        if (control_block_) {
            control_block_->increment_weak();
        }
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    WeakPtr(WeakPtr<U>&& other) noexcept
        : stored_ptr_(std::exchange(other.stored_ptr_, nullptr)),
          control_block_(std::exchange(other.control_block_, nullptr)) {
    }

    WeakPtr(const WeakPtr& other) noexcept
        : stored_ptr_(other.stored_ptr_),
          control_block_(other.control_block_) {
        if (control_block_) {
            control_block_->increment_weak();
        }
    }

    WeakPtr(WeakPtr&& other) noexcept
        : stored_ptr_(std::exchange(other.stored_ptr_, nullptr)),
          control_block_(std::exchange(other.control_block_, nullptr)) {
    }

    ~WeakPtr() {
        if (control_block_) {
            control_block_->decrement_weak();
        }
    }

    WeakPtr& operator=(const WeakPtr& other) noexcept {
        if (this != &other) {
            WeakPtr(other).swap(*this);
        }
        return *this;
    }

    WeakPtr& operator=(WeakPtr&& other) noexcept {
        WeakPtr(std::move(other)).swap(*this);
        return *this;
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    WeakPtr& operator=(const SharedPtr<U>& ptr) noexcept {
        WeakPtr(ptr).swap(*this);
        return *this;
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    WeakPtr& operator=(const WeakPtr<U>& other) noexcept {
        WeakPtr(other).swap(*this);
        return *this;
    }

    template <typename U>
        requires std::is_convertible_v<U*, T*>
    WeakPtr& operator=(WeakPtr<U>&& other) noexcept {
        WeakPtr(std::move(other)).swap(*this);
        return *this;
    }

    void swap(WeakPtr& other) noexcept {
        std::swap(stored_ptr_, other.stored_ptr_);
        std::swap(control_block_, other.control_block_);
    }

    bool expired() const noexcept {
        return use_count() == 0;
    }

    size_t use_count() const noexcept {
        return control_block_ ? control_block_->use_count() : 0;
    }

    SharedPtr<T> lock() const noexcept {
        if (control_block_ && !expired()) {
            control_block_->increment_strong();
            return SharedPtr<T>(stored_ptr_, control_block_);
        }
        return SharedPtr<T>();
    }

private:
    template <typename U>
    friend class WeakPtr;
    template <typename U>
    friend class SharedPtr;

    T* stored_ptr_;
    ControlBlockBase* control_block_;
};

template <typename T>
class EnableSharedFromThis {
public:
    SharedPtr<T> shared_from_this() {
        auto ptr = weak_this_.lock();
        if (!ptr) {
            throw std::bad_weak_ptr();
        }
        return ptr;
    }

    SharedPtr<const T> shared_from_this() const {
        auto ptr = weak_this_.lock();
        if (!ptr) {
            throw std::bad_weak_ptr();
        }
        return ptr;
    }

protected:
    EnableSharedFromThis() noexcept = default;
    ~EnableSharedFromThis() = default;
    EnableSharedFromThis(const EnableSharedFromThis&) noexcept = default;
    EnableSharedFromThis& operator=(const EnableSharedFromThis&) noexcept = default;

private:
    template <typename U>
    friend class SharedPtr;

    mutable WeakPtr<T> weak_this_;
};

template <typename T, typename Alloc, typename... Args>
SharedPtr<T> allocateShared(const Alloc& alloc, Args&&... args) {
    using ControlBlockType = ControlBlockMakeShared<T, Alloc>;
    using ControlBlockTraits =
        typename std::allocator_traits<Alloc>::template rebind_traits<ControlBlockType>;
    using ControlBlockAlloc = typename ControlBlockTraits::allocator_type;

    ControlBlockAlloc control_block_alloc(alloc);
    ControlBlockType* control_block = ControlBlockTraits::allocate(control_block_alloc, 1);
    try {
        std::construct_at(control_block, alloc, std::forward<Args>(args)...);
        return SharedPtr<T>(control_block->get_object_ptr(), control_block);
    } catch (...) {
        ControlBlockTraits::deallocate(control_block_alloc, control_block, 1);
        throw;
    }
}

template <typename T, typename... Args>
SharedPtr<T> makeShared(Args&&... args) {
    return allocateShared<T>(std::allocator<T>(), std::forward<Args>(args)...);
}
