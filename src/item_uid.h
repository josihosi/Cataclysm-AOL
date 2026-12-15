#pragma once
#ifndef CATA_SRC_ITEM_UID_H
#define CATA_SRC_ITEM_UID_H

#include <cstdint>
#include <iosfwd>

class JsonOut;

// Generate a fresh UID from the global counter.
// Returns 0 if the game state is not yet initialized.
int64_t generate_next_item_uid();

// Decoding a private submap can expand identical stacks or migrate items
// from before UIDs existed. Those items need distinct IDs for selection,
// but only a committed transfer can advance the world's counter.
class pending_item_uids
{
        friend class scoped_item_preview;
    public:
        pending_item_uids();
        bool activate();
    private:
        int64_t first;
        int64_t next;
};

// For read-only builders that construct disposable items (recipe names,
// pseudo-tools, etc.). Never span a user action or retain the temporary
// items as world objects. Loading an actual legacy item still allocates an ID.
class scoped_item_preview
{
    public:
        scoped_item_preview();
        explicit scoped_item_preview( pending_item_uids &ids );
        ~scoped_item_preview();
        scoped_item_preview( const scoped_item_preview & ) = delete;
        scoped_item_preview &operator=( const scoped_item_preview & ) = delete;
    private:
        bool previous;
        int64_t *previous_counter;
};

class item_uid
{
    public:
        item_uid() : value( 0 ) {}

        explicit item_uid( int64_t i ) : value( i ) {}

        static item_uid fresh();

        // Copy: generate fresh UID (like safe_reference_anchor)
        item_uid( const item_uid & ) : value( fresh().value ) {}

        // Move: transfer value, zero source
        item_uid( item_uid &&other ) noexcept : value( other.value ) {
            other.value = 0;
        }

        // Copy assignment: generate fresh UID
        item_uid &operator=( const item_uid & ) {
            value = fresh().value;
            return *this;
        }

        // Move assignment: transfer value, zero source
        item_uid &operator=( item_uid &&other ) noexcept {
            value = other.value;
            other.value = 0;
            return *this;
        }

        bool is_valid() const {
            return value > 0;
        }

        int64_t get_value() const {
            return value;
        }

        void serialize( JsonOut & ) const;
        void deserialize( int64_t );

    private:
        int64_t value;
};

inline bool operator==( const item_uid &l, const item_uid &r )
{
    return l.get_value() == r.get_value();
}

inline bool operator!=( const item_uid &l, const item_uid &r )
{
    return l.get_value() != r.get_value();
}

std::ostream &operator<<( std::ostream &o, const item_uid &id );

#endif // CATA_SRC_ITEM_UID_H
