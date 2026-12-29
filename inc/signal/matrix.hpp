#pragma once

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <vector>

template <typename T>
class Matrix {
	public:
		Matrix() = default;
		Matrix(std::size_t new_rows, std::size_t new_cols) : data(new_rows * new_cols), rows(new_rows), cols(new_cols) {}

		void set(std::size_t row, std::size_t col, T value) { data[row * cols + col] = value; }
		T get(std::size_t row, std::size_t col) const { return data[row * cols + col]; }

		std::size_t get_rows() const { return rows; }
		std::size_t get_cols() const { return cols; }

		void swap_rows(std::size_t row_1, std::size_t row_2);
		void xor_rows(std::size_t row, std::size_t other); // row = row XOR other

		void print() const;
	private:
		std::vector<T> data;
		std::size_t rows = 0, cols = 0;
};

template <typename T>
void Matrix<T>::swap_rows(std::size_t row_1, std::size_t row_2) {
	if (row_1 != row_2) {
		T* first = data.data() + row_1 * cols;
		std::swap_ranges(first, first + cols, data.data() + row_2 * cols);
	}
}

template <typename T>
void Matrix<T>::xor_rows(std::size_t row, std::size_t other) {
	T* to = data.data() + row * cols;
	const T* from = data.data() + other * cols;

	for (std::size_t i = 0; i < cols; i++) {
		to[i] = static_cast<T>(to[i] ^ from[i]);
	}
}

template <typename T>
void Matrix<T>::print() const {
	for (std::size_t i = 0; i < rows; i++) {
		for (std::size_t j = 0; j < cols; j++) {
			std::cout << +get(i, j) << " "; // + prints bytes as numbers
		}
		std::cout << std::endl;
	}
}
