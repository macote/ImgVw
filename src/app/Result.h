#pragma once

#include "AppError.h"

#include <optional>
#include <utility>
#include <variant>

template <typename T, typename E = AppError>
class Result final
{
  public:
    static Result Success(T value)
    {
        return Result(std::in_place_index<0>, std::move(value));
    }

    static Result Failure(E error)
    {
        return Result(std::in_place_index<1>, std::move(error));
    }

    explicit operator bool() const
    {
        return data_.index() == 0;
    }

    const T& Value() const &
    {
        return std::get<0>(data_);
    }

    T& Value() &
    {
        return std::get<0>(data_);
    }

    T&& Value() &&
    {
        return std::get<0>(std::move(data_));
    }

    const T* operator->() const
    {
        return &Value();
    }

    const T& operator*() const
    {
        return Value();
    }

    const E& Error() const
    {
        return std::get<1>(data_);
    }

  private:
    template <std::size_t I, typename U>
    Result(std::in_place_index_t<I> index, U&& value) : data_(index, std::forward<U>(value))
    {
    }

    std::variant<T, E> data_;
};

template <typename E>
class Result<void, E> final
{
  public:
    static Result Success()
    {
        return Result(std::nullopt);
    }

    static Result Failure(E error)
    {
        return Result(std::move(error));
    }

    explicit operator bool() const
    {
        return !error_;
    }

    const E& Error() const
    {
        return error_.value();
    }

  private:
    explicit Result(std::optional<E> error) : error_(std::move(error)) {}

    std::optional<E> error_;
};
