//
//  Scheduler.hpp
//  CloudSim
//

#ifndef Scheduler_hpp
#define Scheduler_hpp

#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <limits>

#include "Interfaces.h"

class Scheduler {
public:
    Scheduler() : total_machines(0) {}

    void Init();
    void MigrationComplete(Time_t time, VMId_t vm_id);
    void NewTask(Time_t now, TaskId_t task_id);
    void PeriodicCheck(Time_t now);
    void Shutdown(Time_t now);
    void TaskComplete(Time_t now, TaskId_t task_id);
    void OnMachineReady(Time_t now, MachineId_t machine_id);
    void BoostMachineForSlaTask(TaskId_t task_id);

private:
    std::vector<bool> pool_machine;
    std::vector<VMId_t> vm_for_machine;
    std::unordered_map<TaskId_t, MachineId_t> task_to_machine;
    std::unordered_map<MachineId_t, TaskId_t> pending_wake_task;
    std::unordered_set<MachineId_t> waking;

    unsigned total_machines;
};

#endif /* Scheduler_hpp */