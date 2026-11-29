CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -std=c11
TARGET  = warehouse_optimizer
SRC     = src/warehouse_optimizer.c

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) $(SRC) -o $(TARGET)

run: $(TARGET)
	./$(TARGET) data/products.csv data/orders_1000.csv web/results_1000.json

clean:
	rm -f $(TARGET) *.o
