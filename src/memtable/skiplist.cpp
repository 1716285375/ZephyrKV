#include "memtable/skiplist.h"

namespace zephyrkv {

SkipList::SkipList(KeyComparator cmp)
    : compare_(std::move(cmp)),
      head_(NewNode("", "", kMaxHeight)),
      max_height_(1),
      count_(0),
      memory_usage_(0),
      rng_(std::random_device{}()) {
    memory_usage_ += sizeof(SkipList) + sizeof(Node) + kMaxHeight * sizeof(Node*);
}

SkipList::~SkipList() {
    Node* node = head_;
    while (node) {
        Node* next = node->next[0];
        delete node;
        node = next;
    }
}

SkipList::Node* SkipList::NewNode(const std::string& key,
                                   const std::string& value, int height) {
    return new Node(key, value, height);
}

int SkipList::RandomHeight() {
    int height = 1;
    while (height < kMaxHeight && (rng_() % 4) == 0) {
        ++height;
    }
    return height;
}

SkipList::Node* SkipList::FindGreaterOrEqual(const std::string& key,
                                              Node** prev) const {
    Node* x = head_;
    int level = max_height_ - 1;
    while (level >= 0) {
        Node* next = x->next[level];
        if (next != nullptr && compare_(next->key, key) < 0) {
            x = next;
        } else {
            if (prev) prev[level] = x;
            --level;
        }
    }
    return x->next[0];
}

void SkipList::Insert(const std::string& key, const std::string& value) {
    Node* prev[kMaxHeight];
    Node* x = FindGreaterOrEqual(key, prev);

    if (x != nullptr && compare_(x->key, key) == 0) {
        size_t old_val_size = x->value.size();
        x->value = value;
        memory_usage_ += value.size();
        if (memory_usage_ >= old_val_size) {
            memory_usage_ -= old_val_size;
        }
        return;
    }

    int height = RandomHeight();
    if (height > max_height_) {
        for (int i = max_height_; i < height; ++i) {
            prev[i] = head_;
        }
        max_height_ = height;
    }

    Node* new_node = NewNode(key, value, height);
    for (int i = 0; i < height; ++i) {
        new_node->next[i] = prev[i]->next[i];
        prev[i]->next[i] = new_node;
    }

    ++count_;
    memory_usage_ += sizeof(Node) + height * sizeof(Node*) +
                     key.size() + value.size();
}

bool SkipList::Search(const std::string& key, std::string* value) const {
    Node* x = FindGreaterOrEqual(key, nullptr);
    if (x != nullptr && compare_(x->key, key) == 0) {
        if (value) *value = x->value;
        return true;
    }
    return false;
}

// ---------- Iterator ----------

SkipList::Iterator::Iterator(const SkipList* list)
    : list_(list), node_(nullptr) {}

bool SkipList::Iterator::Valid() const {
    return node_ != nullptr;
}

void SkipList::Iterator::SeekToFirst() {
    node_ = list_->head_->next[0];
}

void SkipList::Iterator::Seek(const std::string& target) {
    node_ = list_->FindGreaterOrEqual(target, nullptr);
}

void SkipList::Iterator::Next() {
    assert(Valid());
    node_ = node_->next[0];
}

const std::string& SkipList::Iterator::key() const {
    assert(Valid());
    return node_->key;
}

const std::string& SkipList::Iterator::value() const {
    assert(Valid());
    return node_->value;
}

}  // namespace zephyrkv
