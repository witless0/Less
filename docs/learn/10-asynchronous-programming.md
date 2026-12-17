# 10. Asynchronous tasks

[Previous](09-classes-and-extension-methods.md) · [Course index](../tutorial.md) · [Next](11-pointers-and-native-builds.md)

Async functions let a program wait for a timer or the result of an operation while other ready tasks advance. In Less, `async int work()` exposes a `Task<int>` to its caller and returns an `int` inside the body. `async void` exposes `Task<void>`.

## Create a task and await it

Save as `async_lesson.les`.

<!-- course-example: {"file": "async_lesson.les", "stdout": "Result: 42"} -->
```less
import std.console as console;
import std.task as task;

async int doubleLater(int value) {
    await task.delay(0.001);
    return value * 2;
}

async int main() {
    try {
        int result = await task.withTimeout(doubleLater(21), 1.0);
        console.writeLine($"Result: {result}");
        return 0;
    } catch (TaskTimeout error) {
        console.writeLine("The task timed out.");
        return 1;
    }
}
```

It prints `Result: 42`. Calling `doubleLater(21)` constructs a task. It starts on `start`, `get`, or `await`. `await` can suspend the parent until the result is ready. Typed errors travel with the task and are handled when the result is requested.

## Understand the lifetime

An async task owns its coroutine frame. Moving or awaiting a task consumes its handle. Parameters may live longer than the caller, so async functions require owned storage. Use `new string` or `new SomeClass` when the coroutine needs a separate value. Save a task with `var` when its deferred error types need to stay attached.

A cooperative scheduler advances ready tasks at suspension points. A long computation without a suspension point can stall the scheduler. In a game loop, use `task.pollReady(budget)` to bound how many ready steps are processed. Avoid blocking with `get()` inside another async task. The editor can flag this with `W_BLOCKING_TASK_GET`.

## Combine work

| Goal | Library operation |
| --- | --- |
| Wait for both or every task | `join` and `joinAll` |
| Use the first result and cancel the remaining work | `race` and `raceAll` |
| Limit waiting time | `withTimeout`, `withTimeoutOr`, and `completesWithin` |
| Tie tasks to a synchronous callback's lifetime | `scoped` and `scopedAll` |
| Run asynchronous file or HTTP work | `std.io`, `std.save`, and `std.http` |

Cancellation of a task can end the wait and release the coroutine frame. A background OS operation may still finish after the caller cancels, so do not assume canceled writes are rolled back. [Async runtime and grouping rules](../game-development.md#async-and-await)

## Practice

- Give `withTimeout` a zero timeout and explain why the delayed task cannot yield the result in time.
- Start two tasks with different delays and use `race` to observe which one finishes first.
- Decide where an I/O error should be handled when a game loads a save. The loading task and the game menu have different responsibilities.

---

[Previous](09-classes-and-extension-methods.md) · [Course index](../tutorial.md) · [Next](11-pointers-and-native-builds.md)
