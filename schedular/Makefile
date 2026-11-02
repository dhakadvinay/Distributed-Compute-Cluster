CC     = gcc
CFLAGS = -Wall -Wextra -Werror -O2 -pthread -Icommon

COMMON_OBJS = common/logger.o
SCHED_OBJS  = scheduler/main.o scheduler/cli.o $(COMMON_OBJS)

all: scheduler

scheduler: $(SCHED_OBJS)
	$(CC) $(CFLAGS) -o $@ $(SCHED_OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f scheduler worker client common/*.o scheduler/*.o`